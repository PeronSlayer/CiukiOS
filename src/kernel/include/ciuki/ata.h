/* F1 SFF ATA PIO/DMA and its register/time test boundary.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_ATA_H
#define CIUKI_ATA_H

#include "sync.h"
#include "ata_dma.h"
#include "ata_chipset.h"
#include "ata_eh.h"
#include "../../fs/blkdev.h"

#define ATA_CHANNELS 8u
#define ATA_DEVICES 2u
#define ATA_COMMAND_MS 30000u
#define ATA_FLUSH_MS 60000u
#define ATAPI_COMMAND_MS 2000u
#define ATAPI_START_MS 10000u
/* fx-hlautorun: a medium-access packet (READ(10), READ CD, READ TOC, READ
 * CAPACITY, READ SUB-CHANNEL, PLAY AUDIO MSF, PAUSE/RESUME) may have to spin
 * an idle drive up first; the drive keeps BSY meanwhile (MMC power
 * conditions). Linux sr uses SR_TIMEOUT 30 s for these commands, old ide-cd
 * ATAPI_WAIT_PC 60 s. The 2 s ordinary deadline quarantined the channel of
 * a drive that had idled for two minutes (beta-img13, LBA 29199). */
#define ATAPI_MEDIUM_MS 30000u
/* A medium-access packet answered with NOT READY 04/01 (becoming ready) is
 * repeated after this pause, within ATAPI_MEDIUM_MS (Linux scsi_lib
 * ACTION_DELAYED_RETRY; the USB storage bind uses the same 100 ms). */
#define ATAPI_BECOMING_READY_MS 100u
uint32_t atapi_packet_deadline_ms(const uint8_t *packet, unsigned length);
#define ATAPI_MAX_BYTES 65536u
/* Fixed-format sense data kept for the pass-through (SPC-2 7.20.2: 18 bytes
 * with an additional sense length of 10; ASPI's SENSE_LEN is 14). */
#define ATAPI_SENSE_BYTES 18u
enum atapi_media { ATAPI_UNKNOWN, ATAPI_READY, ATAPI_NO_MEDIUM, ATAPI_NOT_READY, ATAPI_CHANGED };
/* f5-12B2: READ TOC format 0 (LBA) cached per media_generation. CONTROL
 * bit 2 marks a data track (MMC-3 Table 222); audio_only means no data
 * track at all; first track audio means "ready for CD audio, not
 * mountable" (F4 keeps mounting the first data session only). */
#define ATAPI_TOC_TRACKS 99u
#define ATAPI_TOC_BYTES (4u + 8u * (ATAPI_TOC_TRACKS + 1u))
#define ATAPI_CD_SECTOR 2352u
#define ATAPI_CD_READ_MAX 27u
struct atapi_toc {
    uint32_t generation;
    uint8_t first, last, count;
    bool valid, audio_only, first_audio;
    uint8_t control[ATAPI_TOC_TRACKS], adr[ATAPI_TOC_TRACKS], number[ATAPI_TOC_TRACKS];
    uint32_t start[ATAPI_TOC_TRACKS];
    uint32_t leadout;
};

struct ata_port_ops {
    uint8_t (*in8)(void *ctx, uint16_t port);
    void (*out8)(void *ctx, uint16_t port, uint8_t value);
    uint16_t (*in16)(void *ctx, uint16_t port);
    void (*out16)(void *ctx, uint16_t port, uint16_t value);
    uint64_t (*now_ms)(void *ctx);
    /* Map an absolute boundary-clock deadline to scheduler PIT ticks.
     * Fakes may accelerate time, without changing production timeouts. */
    uint64_t (*deadline_ticks)(void *ctx, uint64_t deadline_ms);
    int (*delay_us)(void *ctx, uint32_t us);
    /* Optional bounded string-I/O bursts; synthetic ports may use word I/O. */
    void (*insw)(void *ctx, uint16_t port, void *buffer, uint32_t words);
    void (*outsw)(void *ctx, uint16_t port, const void *buffer, uint32_t words);
};

struct ata_channel;
struct ata_device {
    struct blkdev block;
    struct ata_channel *channel;
    unsigned unit;
    bool present, atapi, identified, lba48, flush_ext;
    /* G11: IDENTIFY word 82 bit 3 (Power Management feature set: IDLE E3h
     * with a standby timer); standby_count is the last accepted count. */
    bool power_mgmt, standby_refused;
    bool power_sleep_refused;
    uint8_t standby_count;
    char model[41];                 /* printable, whitespace replaced by '_' */
    char serial[21], firmware[9];   /* f9-02: IDENTIFY words 10-19 and 23-26, trimmed */
    /* fx-piixmwdma round 2: Linux v6.12 ATA_QUIRK_* bits of the unit's
     * IDENTIFY (ata_id_quirks: ATA_QUIRK_NODMA, ATA_QUIRK_IVB). */
    unsigned quirks;
    gen_t generation;              /* last issued command, retained for evidence */
    uint64_t commands, elapsed_ms;
    uint8_t status, error, command;
    uint8_t multiple_max, multiple_sectors;
    bool issued;
    bool dma_enabled, dma_quarantined, dma_configuring;
    bool raid_checked, raid_member;
    const char *raid_reason;
    uint8_t udma_mode;
    /* fx-piixmwdma: udma_mode holds a multiword DMA mode (PIIX/ICH only),
     * selected with SET FEATURES 03h 20h|mode instead of 40h|mode. */
    bool mwdma;
    uint8_t pio_mode;
    bool pio_iordy;
    struct ata_timing_plan pio_timing; /* Prepared independently of UDMA. */
    struct ata_timing_plan power_timing;
    bool power_timing_valid;
    int8_t firmware_udma;            /* measured before the discovery SRST */
    uint64_t dma_requests, dma_bytes, dma_bounces, dma_errors;
    /* f1-92: interrupt edges that were not this command's completion, issued
     * commands completed after their request was interrupted, and failed DMA
     * requests repeated once through PIO. Records are bounded per unit. */
    uint32_t early_irqs, interrupted_inflight, dma_retries;
    uint8_t packet_bytes, packet_type, sense_key, asc, ascq;
    /* fx-dosvideo: ATAPI bus-master DMA for READ(10)/READ CD. packet_dmadir
     * is IDENTIFY PACKET word 62 bit 15 on an ATA/ATAPI-7 device (Features
     * bit 2 then names the device-to-host direction, libata
     * atapi_id_dmadir); packet_dma_reason is why a packet unit stays PIO. */
    bool packet_dmadir;
    const char *packet_dma_reason;
    uint64_t packet_dma_commands, packet_pio_commands;
    const char *ready_stage;
    int ready_error;
    enum atapi_media media;
    uint32_t session_lba;
    uint32_t spinup_generation;
    uint64_t packet_commands, read_blocks, media_writes, max_packet_ms;
    /* f9-01: write-class commands issued to a fixed disk (WRITE, WRITE DMA,
     * emergency write, FLUSH CACHE); Setup mode asserts it stays zero. */
    uint64_t write_commands;
    /* f5-12B2 CD audio: TOC cache, page 2Ah capability bits (fetched once
     * per drive, cd_caps_valid) and the audio-disc readiness flag. */
    struct atapi_toc toc;
    uint8_t cd_caps[12];
    bool cd_caps_valid, audio_only, cd_playing;
    uint64_t cd_audio_sectors, cd_audio_packets, cd_play_commands;
    /* fx-ataerr: libata EH state (docs/design/ata-error-handling.md).
     * eh_stale: the last command of this unit failed, so its Status may
     * still show ERR until the next command is written (libata
     * ata_dev_select waits only for BSY/DRQ). */
    struct ata_eh_device eh;
    bool eh_stale;
    /* fx-ataerr round 2: sectors the last data command moved between host
     * and device before it ended (whole PIO blocks; a DMA command counts
     * all of them, as libata reports no residual for ATA commands): the
     * "transferred" bound of sd_completed_bytes. */
    uint32_t xfer_sectors;
    /* fx-safedisc: the fixed-format sense of the last packet that ended in
     * CHECK CONDITION (REQUEST SENSE under the same channel owner), for the
     * MEDIA_CD_SCSI pass-through; last_sense_bytes 0 when the last packet
     * did not end that way. passthrough_refused: one bit per opcode the
     * pass-through refused on this unit, so each is logged once.
     * passthrough_admin (round 4): one bit per opcode outside the read-only
     * list an administrator sent on this unit, each logged once. */
    uint8_t last_sense[ATAPI_SENSE_BYTES];
    uint8_t last_sense_bytes;
    uint32_t passthrough_refused[8];
    uint32_t passthrough_admin[8];
    /* fx-gtaload review r3: a process disabled media change notification
     * on this unit (IOCTL_STORAGE_MCN_CONTROL, media_cd.c, written under
     * cd_removal_mutex). The optical poll then skips the slot, so a mount
     * check probes the unit again (TEST UNIT READY) instead of trusting the
     * published state, as NT CDFS CdVerifyVcb does on every create. */
    volatile bool mcn_off;
};
/* fx-piixmwdma: the unit's DMA transfer mode as SET FEATURES 03h sets it
 * (Linux include/linux/ata.h XFER_MW_DMA_0 = 0x20, XFER_UDMA_0 = 0x40).
 * The [ata*] records spell the class as the literal ternary
 * mwdma ? "mwdma" : "udma", which scripts/gen_log_schema.py resolves. */
static inline uint8_t ata_dma_xfer(const struct ata_device *d)
{ return (uint8_t)((d->mwdma ? 0x20u : 0x40u) | d->udma_mode); }

/* Pinned until reboot/quiescence; no allocation or work in the IRQ handler.
 * Synthetic channels have native=false: no PIC, registry or physical I/O.
 * Setup/rearming is exclusively for a fresh synthetic device or boot. */
struct ata_channel {
    /* fx-cardbus round 2: a PC Card ATA channel (ata_hotplug_*): its ports
     * and interrupt line are the PC Card port's; hotplug_free: the slot may
     * be taken again (its card left). */
    bool hotplug, hotplug_free;
    struct sata_native_port *sata; /* private native SATA transport, no syscall ABI */
    bool sata_sff; /* combined PATA/ATAPI channel delegated to the F1 transport */
    struct ata_chipset chipset;
    const struct pci_func *pci;
    const struct ata_addin_ops *addin_ops;
    void *addin_ctx;
    volatile uint8_t *mmio;
    uint32_t mmio_phys;
    uint16_t addin_base;
    int addin_claim;
    gen_t addin_generation;
    int peer_claims[2];
    gen_t peer_generations[2];
    bool addin_fault;
    unsigned index;
    bool native_irq, native_irq_attached, modes_published;
    uint8_t selected_shadow;
    bool dma_completion_logged; /* first successful DMA on this channel/boot */
    const struct ata_port_ops *ops;
    void *port_ctx;
    uint16_t base, control;
    unsigned irq;
    struct kmutex mutex;
    struct blk_queue requests;
    struct kwait wait;
    struct ata_device devices[ATA_DEVICES];
    struct ata_device *active;
    struct ata_dma dma;
    gen_t request_generation;
    volatile gen_t irq_generation;
    volatile uint32_t irq_sequence;
    uint32_t media_polls, poll_deferred, poll_forced, packet_wait_ms;
    bool polling;
    volatile uint8_t irq_status;
    uint64_t commands;
    int claims[3];
    gen_t generations[3];
    uint8_t control_shadow;
    uint8_t expiry;                 /* f1-92: why the last expired()/wait ended */
    const char *fault_cause;        /* f1-92: cause carried from DMA to channel fault */
    /* fx-ataerr: while eh_mode is set a failed command is recorded in eh_qc
     * (eh_failed, eh_dev, eh_cause) for libata's EH instead of quarantining
     * the channel; eh_last_reset paces resets (ATA_EH_RESET_COOL_DOWN). */
    bool eh_mode, eh_failed;
    struct ata_device *eh_dev;
    const char *eh_cause;
    struct ata_eh_qc eh_qc;
    uint64_t eh_last_reset;
    uint32_t eh_resets;
    bool native, stopped, discovered, quiescing;
    bool sleeping;
    struct {
        uint32_t bars[6];
        uint16_t command;
        uint8_t config[32];
        uint32_t native[10];
        bool saved;
    } power_context;
    struct task *sleep_owner;
};

const char *ata_channel_owner(unsigned);
/* f9 must consult this before offering a raw installation target. Add-in
 * controllers remain false until the lead's separate hardware qualification. */
bool ata_setup_install_allowed(const struct ata_device *);

int ata_channel_setup(struct ata_channel *channel, unsigned index,
                      const struct ata_port_ops *ops, void *ctx);
/* fx-cardbus round 2: hot-plugged channels, the PC Card ATA functions
 * (Linux v6.12 drivers/ata/pata_pcmcia.c through the PC Card port's libata
 * facade; docs/design/pccard-cardbus.md 9). Task context.
 *   ata_hotplug_slot      a channel slot the boot scan left without
 *                         hardware, or one whose card left (-FS_EBUSY: none);
 *   ata_hotplug_init      the slot as ata_channel_setup makes it, on the
 *                         given ports (PIO, no registry claim: the I/O window
 *                         and the line are the PC Card port's);
 *   ata_hotplug_discover  SRST, signatures and IDENTIFY as at boot: the units
 *                         found (the caller's interrupt member is attached);
 *   ata_hotplug_start     the units the driver keeps (pata_pcmcia drops a
 *                         ghost slave) get the request queue;
 *   ata_hotplug_remove    Stop (FLUSH CACHE first) or a removal (no command):
 *                         requests cancelled, the queue ended, the slot free;
 *   ata_hotplug_suspend/_resume  the PC Card stage's standby (FLUSH CACHE,
 *                         STANDBY IMMEDIATE; after the card is powered and
 *                         configured again IDLE IMMEDIATE and the modes),
 *                         as Linux suspends an ATA port before its parent;
 *   ata_hotplug_irq       the member's handler: true when a command waited. */
int ata_hotplug_slot(void);
struct ata_channel *ata_hotplug_channel(unsigned index);
int ata_hotplug_init(struct ata_channel *, unsigned index, const struct ata_port_ops *, void *ctx,
                     uint16_t base, uint16_t control, unsigned irq);
int ata_hotplug_discover(struct ata_channel *);
int ata_hotplug_start(struct ata_channel *, const bool keep[ATA_DEVICES]);
void ata_hotplug_remove(struct ata_channel *, bool surprise);
int ata_hotplug_suspend(struct ata_channel *);
int ata_hotplug_resume(struct ata_channel *);
bool ata_hotplug_irq(struct ata_channel *);
int ata_channel_discover(struct ata_channel *channel);
void ata_channel_irq(struct ata_channel *channel);
bool ata_channel_idle(struct ata_channel *channel);
bool ata_channel_fence_empty(struct ata_channel *channel); /* a confirmed-empty channel: stop bus master and IRQ, no status read */
/* fx-hlautorun: the power-off fence of one channel. 0 when it proved idle,
 * or when an earlier fault stopped it, it holds only packet devices (no
 * write cache to lose) and its bus master is stopped or revoked with no
 * owner left; -FS_EBUSY otherwise. Terminal, like ata_channel_idle. */
int ata_channel_power_fence(struct ata_channel *channel);
/* The channel index and cause of the last channel that refused the power
 * fence (UINT32_MAX and NULL when none refused). */
uint32_t ata_power_refused_channel(const char **cause);
bool ata_registry_idle(int handle, gen_t generation); /* registry_quiesce proof */
int ata_init(void);                 /* thread context, after kwork_init */
struct ata_device *ata_device_get(unsigned channel, unsigned unit);
/* Inventory includes identified quarantined units; no I/O or recovery. */
const struct ata_device *ata_inventory_get(unsigned channel, unsigned unit);
uint64_t ata_command_count(void);   /* real devices only */
/* Read-only packet boundary. Only the required read/control opcodes are
 * admitted, data is device-to-host, CHECK CONDITION is classified by sense.
 * A media condition returns EIO without poisoning the ATA peer. */
int atapi_packet(struct ata_device *, const uint8_t *packet, unsigned packet_length,
                 void *buffer, uint32_t capacity, uint32_t *done);
int atapi_ready(struct ata_device *); /* new transaction, never retry a read */
int atapi_poll_ready(struct ata_device *); /* -FS_EBUSY defers a background poll */
int atapi_eject(struct ata_device *);
int atapi_start(struct ata_device *);
/* f5-12B2 CD-audio packet paths (src/kernel/drivers/optical_cd.c), MMC-3
 * r10g / SFF-8020i r2.6; each takes the channel mutex through atapi_packet
 * and is refused before any packet when the request is malformed. */
int atapi_cd_toc(struct ata_device *, bool refresh);        /* READ TOC 43h format 0, LBA */
/* Recheck generation under the F4 channel mutex, after waiting for a peer. */
int atapi_packet_generation(struct ata_device *, const uint8_t *, unsigned,
                            void *, uint32_t, uint32_t *, uint32_t generation);
int atapi_cd_caps(struct ata_device *);                     /* MODE SENSE(10) 5Ah page 2Ah */
int atapi_cd_read_check(struct ata_device *, uint32_t generation, uint32_t lba, uint32_t sectors);
int atapi_cd_read_audio(struct ata_device *, uint32_t generation, uint32_t lba,
                        uint32_t sectors, void *buffer);    /* READ CD BEh, CD-DA, user data */
int atapi_cd_play(struct ata_device *, uint32_t generation, uint32_t start_lba, uint32_t end_lba); /* 47h */
int atapi_cd_pause(struct ata_device *, uint32_t generation, bool resume);                        /* 4Bh */
int atapi_cd_stop(struct ata_device *, uint32_t generation);                                      /* 4Eh */
int atapi_cd_position(struct ata_device *, uint32_t generation, uint8_t *audio_status,
                      uint8_t *track, uint8_t *index, uint32_t *absolute, uint32_t *relative);     /* 42h */
int atapi_cd_load(struct ata_device *);                     /* START STOP UNIT LoEj=1 Start=1 */
/* fx-safedisc: the MEDIA_CD_SCSI pass-through. atapi_passthrough_allowed
 * names the read-only opcodes a caller may send (no data-out command, no
 * eject or medium lock, START STOP UNIT only as a plain spin-up);
 * atapi_passthrough_transfer is the most data-in bytes the packet itself
 * asks for (allocation length, or blocks times the largest sector size;
 * UINT32_MAX above ATAPI_MAX_BYTES). atapi_passthrough sends one such
 * packet, never retried and always by PIO (round 2, F1). Data the drive
 * sends beyond `capacity`, up to the packet's own transfer, is read and
 * discarded and counted in `overrun` (round 2, F2: Linux's ATAPI drain,
 * ASPI's data overrun); it is never an HSM failure. A CHECK CONDITION with
 * the unit still up returns -FS_EIO with the drive's sense in `sense`
 * (`sense_bytes` 0 otherwise). Returns -FS_EOPNOTSUPP for a command outside
 * the list and -FS_EFBIG for a transfer above ATAPI_MAX_BYTES. A command is
 * sent while the drive plays CD audio, as Windows 98 sends it (round 3); the
 * kernel's play record is refreshed afterwards. `contended` is whether
 * another task waited for the channel during the packet (F6).
 * Round 4: atapi_passthrough_full is an administrator's command (Windows XP
 * SPTI, lead decision): any opcode. A listed opcode behaves as above (and
 * cannot be data-out: -FS_EINVAL). Outside the list, `out` names the data
 * phase: data-in is bounded by `capacity` and drained beyond it up to
 * ATAPI_MAX_BYTES (overrun); data-out sends at most `capacity` bytes from
 * `buffer` (`done` is what the drive took); a phase in the other direction,
 * or more data-out than `capacity`, is a transport failure. Such a command
 * gets at least ATAPI_MEDIUM_MS, is sent during CD audio play (a load or
 * eject too), and PLAY AUDIO (10)/(12)/MSF and STOP PLAY/SCAN update the
 * play record. Round 5: `out` with `capacity` 0 is a command without data
 * (SPTI's DataTransferLength 0); `timeout_seconds` (SPTI's TimeOutValue, at
 * most ATAPI_PT_TIMEOUT_MAX_S, else -FS_EINVAL) lengthens the
 * command's deadline, never shortens it (0: the kernel's deadline). */
struct atapi_passthrough {
    uint32_t drain;        /* internal: the bytes the drive may send beyond the buffer */
    uint32_t done;         /* bytes placed in (data-out: taken from) the buffer */
    uint32_t overrun;      /* bytes read beyond the buffer and discarded */
    bool contended;
    bool admin;            /* internal: atapi_passthrough_full */
    bool out;              /* internal: a data-out command */
    uint32_t timeout_ms;   /* internal: an administrator's SPTI TimeOutValue (round 5) */
    uint32_t sense_bytes;
    uint8_t sense[ATAPI_SENSE_BYTES];
};
/* F6, round 3: after a pass-through packet that another task waited for,
 * the caller waits until a waiter owns the channel, at most this long (the
 * fair hand-off: queued requests run between two CD commands). */
#define ATAPI_HANDOFF_MS 50u
bool atapi_passthrough_allowed(const uint8_t *packet, unsigned length);
uint32_t atapi_passthrough_transfer(const uint8_t *packet, unsigned length);
/* Round 5 (review R2-1): the data-in bound of a listed command, Linux's:
 * `want` (atapi_passthrough_transfer) rounded up to even (atapi_xlat's even
 * byte count limit), and for every command but READ(10)/(12), READ CD and
 * READ CD MSF (libata's ATAPI_MISC) at least `capacity` + ATAPI_PT_DRAIN
 * (ATAPI_MAX_DRAIN, ata_scsi_dma_need_drain); never above ATAPI_MAX_BYTES. */
#define ATAPI_PT_DRAIN 16384u
/* Round 5 (review R2-4): the longest TimeOutValue an administrator's
 * pass-through takes, 30 hours (ReactOS sptilib PASSTHROUGH_CMD_TIMEOUT_MAX_SEC;
 * MEDIA_CD_SCSI's CIUKI_CD_SCSI_TIMEOUT_MAX). */
#define ATAPI_PT_TIMEOUT_MAX_S 108000u
uint32_t atapi_passthrough_drain_bound(const uint8_t *packet, unsigned length, uint32_t want, uint32_t capacity);
int atapi_passthrough(struct ata_device *, const uint8_t *packet, unsigned length, void *buffer,
                      uint32_t capacity, struct atapi_passthrough *);
int atapi_passthrough_full(struct ata_device *, const uint8_t *packet, unsigned length, void *buffer,
                           uint32_t capacity, bool out, uint32_t timeout_seconds, struct atapi_passthrough *);
/* Round 5 (review R2-6): test-and-set of one opcode's bit in a per-unit log
 * bitmap (passthrough_refused, passthrough_admin) inside a short irq_save
 * section, this uniprocessor's lock for a few instructions; true the first
 * time, so the caller logs once. Not the channel mutex: a refusal must not
 * wait behind another task's command. */
bool atapi_opcode_once(uint32_t bitmap[8], uint8_t opcode);
int atapi_cd_range_check(const struct atapi_toc *, uint32_t lba, uint32_t sectors); /* audio only */
void atapi_lba_to_msf(uint32_t lba, uint8_t msf[3]);
uint32_t atapi_msf_to_lba(const uint8_t msf[3]);

int probe_ata(void);
int probe_ata_fault(void);
int probe_partition(void);

#endif
