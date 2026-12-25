# ATA/SATA error handling per request (fx-ataerr)

Directive: [fx-ataerr](../directives/fx-ataerr.md). Research and implementation
2026-11-28 (workstation `date` checked). Evidence:
[docs/validation/fx-ataerr.md](../validation/fx-ataerr.md); commands and exit
codes in `build/codex/ataerr-report.md`.

## The defect

fx-dosclose round 2 (decision 1 of its report, `docs/validation/fx-dosclose.md`)
found that the parallel ATA driver (`ata.c` `failure`) stopped the whole
channel, quarantined both units and the channel's registry claims after any
issued failure, and that the native SATA driver (`sata_native.c`) reset the
port after any failure and quarantined it after a failed write. A single
unreadable or unwritable sector therefore made every FAT volume on that disk
read-only. f1-92 had added one exception: a DMA failure with an idle drive and
master was repeated once by PIO and DMA was switched off for the unit.

## Sources

The donor is Linux **v6.12**, the same tag as the SATA port. The files are
pinned in `third_party/linux-sata/UPSTREAM.json` (sha256) and kept, unmodified
with their notices, in `third_party/linux-sata/upstream/`;
`tests/host/ata_eh_sources_test.py` compares the constants, tables and rules
below with that text.

| File (v6.12) | Copied | Where |
| --- | --- | --- |
| [drivers/ata/libata-eh.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libata-eh.c) | `ata_eh_link_autopsy` (one qc), `ata_eh_analyze_tf`, `ata_eh_categorize_error`, `ata_eh_speed_down_verdict` (rules 1-5), `ata_eh_speed_down`, `ata_eh_worth_retry`, the error ring, `ata_eh_handle_dev_fail` (`ATA_EH_DEV_TRIES`), `ata_eh_dev_disable`, `ata_eh_recover`, `ata_eh_reset` (`ata_eh_reset_timeouts` 10/10/35/5 s, `ATA_EH_RESET_COOL_DOWN` 5 s), `ata_eh_revalidate_and_attach`, `ata_set_mode` (DUBIOUS_XFER), `ata_eh_maybe_retry_flush`, `atapi_eh_clear_ua` (`ATA_EH_UA_TRIES`), `ata_eh_cmd_timeout_table`, `ata_eh_finish` | `drivers/ata_eh.c`, `drivers/ata_eh_sff.inc`, `drivers/sata_native.c` |
| [drivers/ata/libata-sff.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libata-sff.c) | `ata_sff_error_handler`, `ata_bmdma_error_handler` (a BMDMA timeout with DMA_ERR is a host bus error, not frozen), `ata_bmdma_port_intr`, `ata_sff_drain_fifo`, `ata_sff_freeze`, `ata_sff_prereset` (`ATA_EH_PRERESET_TIMEOUT`), `ata_sff_softreset`, `ata_bus_softreset`, `ata_sff_wait_after_reset` (`ATA_WAIT_AFTER_RESET` 150 ms), `ata_sff_postreset`, `ata_sff_hsm_move` (HSM vs device error) | `drivers/ata.c`, `drivers/ata_eh_sff.inc` |
| [drivers/ata/libata-core.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libata-core.c) | `ata_down_xfermask_limit`, `ata_verify_xfer`, `ata_dev_same_device`, `ata_dev_revalidate`, `ata_do_set_mode`, `ata_dev_set_mode`, `ata_tf_read_block` | `drivers/ata_eh.c`, `drivers/ata_eh_sff.inc` |
| [drivers/ata/libata-sata.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libata-sata.c) | `sata_down_spd_limit`, `sata_set_spd` | `drivers/sata_controller.c` |
| [drivers/ata/libata-scsi.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libata-scsi.c) | `ata_to_sense_error`, `ata_gen_ata_sense` (what the upper layer receives) | `drivers/ata_eh.c` |
| [drivers/ata/libahci.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libahci.c), [ahci.h](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/ahci.h), [sata_promise.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/sata_promise.c), [sata_sil.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/sata_sil.c) (already pinned) | `ahci_error_intr` (TF_ERR, UNK_FIS, HBUS, IF_ERR, `PORT_IRQ_FREEZE`), `ahci_error_handler` (engine restart), `pdc_error_intr`, `sil_host_intr` | `drivers/sata_controller.c` |
| [include/linux/libata.h](https://github.com/torvalds/linux/blob/v6.12/include/linux/libata.h), [drivers/ata/libata.h](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libata.h) | `AC_ERR_*`, `ATA_EH_*` actions, `ATA_ERING_SIZE`, `ATA_EH_DEV_TRIES`, `ATA_DNXFER_*`, `ATA_TMOUT_INTERNAL_QUICK` | `include/ciuki/ata_eh.h` |
| [drivers/scsi/sd.h](https://github.com/torvalds/linux/blob/v6.12/drivers/scsi/sd.h) | `SD_MAX_RETRIES` 5, the `cmd->allowed` budget sd gives READ/WRITE/SYNCHRONIZE CACHE (`sd.c` 1166, 1410; sha256 `7c6802ba7a5bf6433c127e734e4e591ccee5741121efcd68912039b5d1928bc5`) | `ATA_EH_SD_MAX_RETRIES` |
| [drivers/scsi/scsi_error.c](https://github.com/torvalds/linux/blob/v6.12/drivers/scsi/scsi_error.c) (not vendored, sha256 `09ad1257bfafe95ae735c6f38344e5fca95bdc64eb44b7f657b6361f4dcf6689`) | `scsi_eh_flush_done_q` / `scsi_cmd_retry_allowed` (`++retries <= allowed`): a qc EH marked retryable is reissued at most 5 times | `eh_retry_budget`, `native_command` |

ATA/ATAPI-6 T13/1410D r3a (the PDF `ata.c` already cites): the "Error
outputs" of FLUSH CACHE (8.12.6), READ DMA (8.25.6), READ SECTOR(S) (8.34.6),
WRITE DMA (8.55.6) and WRITE SECTOR(S) (8.62.6) put the address of the first
unrecoverable error in the LBA registers (LBA 47:24 with HOB for the EXT
forms) and define UNC, IDNF, ABRT and ICRC. The Windows 95 DDK "About Port
Drivers" (cited in fx-dosclose) gives adapter-level error recovery to the port
driver per request; it describes no algorithm, so Linux's is the one copied.

## Classification (`ata_eh_autopsy`, one command per port)

| Failure | libata class | Action | Retried | Speed-down category | Upper layer |
| --- | --- | --- | --- | --- | --- |
| UNC or AMNF in Error | `AC_ERR_DEV\|MEDIA` | revalidate | no | none | MEDIUM ERROR 11/04 (13/00 for AMNF) and the LBA |
| IDNF | `DEV\|INVALID` | revalidate | yes (I/O) | none | ILLEGAL REQUEST 21/00 |
| ABRT only, or DF | `DEV` | revalidate | yes (I/O) | UNK_DEV | ILLEGAL REQUEST 21/04 while DRDY is set (`ata_to_sense_error` tests DRDY before DF), HARDWARE ERROR 44/00 without DRDY |
| ICRC (UDMA) | `ATA_BUS` (DEV dropped) | reset | yes | ATA_BUS | ABORTED COMMAND 47/00 |
| deadline, missing BM Interrupt after the f1-92 grace | `TIMEOUT` (+`HSM` when BSY) | freeze, reset | yes | TOUT_HSM | ABORTED COMMAND 47/00 |
| status without DRDY, DRQ at the end, BM still Active, master never started, 00h/FFh | `HSM` | freeze, reset | yes | TOUT_HSM (I/O) | by status |
| bus-master Error bit (also when it ends in a timeout) | `HOST_BUS` | revalidate | yes | none (never slows the unit) | by status |
| DMA set-up never issued | `SYSTEM` | revalidate | yes | none | |
| FLUSH the device refused | `DEV` | none | no (cached data lost) | none | by status, LBA |
| FLUSH timeout/HSM | `TIMEOUT`/`HSM` | reset, then FLUSH once more inside EH | yes | none | |

`ata_eh_worth_retry`: media errors are never retried ("the drive itself has
probably already taken 10-30 seconds doing its own internal retries"); any
other block-layer READ/WRITE is retried; FLUSH (not `ATA_QCFLAG_IO`) only when
the failure was not the device's own error. The budget is sd's
(`SD_MAX_RETRIES` = 5, six attempts). A request cancelled or out of budget
stops between attempts with `-FS_EAGAIN` and no port access (f1-92 rule).

## Recovery on the SFF transport (`ata_eh_sff.inc`)

1. **Freeze**: nIEN, then a Status read retires a pending INTRQ; the bus
   master is stopped first (`ata_bmdma_error_handler`).
2. **Autopsy** (above) and the speed-down rules.
3. **Reset**, when the class asks for it: drain the FIFO of a data-in command
   (`ata_sff_drain_fifo`, at most 64 KiB, only while DRQ is valid), the 5 s
   cool-down between resets of one session, `ata_sff_prereset` (wait up to 10 s
   for BSY to clear; PATA has no hardreset to force), SRST (20 µs, 20 µs),
   150 ms, master and slave ready within the try's deadline (10, 10, 35, 5 s);
   a failed try waits out its deadline. The reset signatures are logged.
   For negotiated PIIX/ICH PIO, install reset-safe host PIO0 before the
   drain/reset (and before revalidation without reset); preserve the saved
   negotiated plans. See the fx-vmdma Round 2 source references in
   [peripheral-driver-coverage.md](peripheral-driver-coverage.md#piixich-emulation-timing-readback-fx-vmdma).
4. **Revalidation**: after a reset every enabled unit, slave first, otherwise the
   failed unit: IDENTIFY (PACKET) with libata's EH timeouts (5/10/30 s,
   growing after each timeout of the class) and the same class, model,
   serial and capacity (`ata_dev_same_device`, `ata_dev_revalidate`).
5. **Transfer modes** for every enabled unit (`ata_do_set_mode`): restore
   negotiated PIIX/ICH host PIO and host DMA even when unchanged after the
   temporary PIO0 setting; other chipsets reprogram lowered DMA modes.
   SET FEATURES XFER polls with nIEN set, using the allowed UDMA mode
   (with post-SETMODE IDENTIFY) or the negotiated PIO mode when IORDY is
   needed. After a reset
   also SET MULTIPLE (CiukiOS establishes the block size itself, as the power
   resume path does).
6. **Packet units after a reset**: `atapi_eh_clear_ua` (TEST UNIT READY, sense
   key from Error 7:4, REQUEST SENSE, at most 5 times).
7. **FLUSH retry** (`ata_eh_maybe_retry_flush`).
8. **Device failure** (`ata_eh_handle_dev_fail`): each failed step costs one of
   three tries (another device, ENODEV, leaves one); the last chance steps the
   PIO limit down; at zero the unit is disabled (`ata_dev_disable`): its block
   device is quarantined, requests get NOT READY 04/21, the peer and the
   channel stay. Otherwise the next round starts with a reset.
9. **Give up**: a reset that fails all four tries disables every device of the
   port (`ata_do_eh`); CiukiOS keeps its channel containment for it (channel
   stopped, both units and the registry claims quarantined, IRQ masked).

Still contained as before, outside EH: a bus master that cannot be proven
stopped (its DMA memory cannot be reused; libata has no equivalent), the
power/quiesce fences, the hardware check's I/O cut-off, chipset/add-in clock
programming and Promise autotiming read-back, IDENTIFY and SET FEATURES at
discovery and power resume, the emergency recorder.

## Speed-down (`ata_eh_speed_down`)

The error ring keeps 32 entries per unit with their time; media and
host-bus errors are not recorded. Rules (v6.12 code: the comment of rule 3
says "more than 8", the code tests `> 6`, which is copied): 1. more than one
dubious ATA_BUS/TOUT_HSM in 5 min: SPEED_DOWN + FALLBACK_TO_PIO, errors
kept; 2. more than one dubious TOUT_HSM/UNK_DEV: NCQ off (no NCQ in CiukiOS);
3. more than 6 ATA_BUS/TOUT_HSM/UNK_DEV in 5 min: FALLBACK_TO_PIO; 4. more
than 3 TOUT_HSM/UNK_DEV in 10 min: NCQ off; 5. more than 3 ATA_BUS/TOUT_HSM
or more than 6 UNK_DEV in 10 min: SPEED_DOWN. A transfer is dubious from each
mode change until a data command of that mode succeeds (`ata_verify_xfer`);
dubious errors count only in rules 1 and 2, so a mode whose commands are all
refused (ABRT) before any verified transfer is not slowed (rule 2 only turns
NCQ off), while from the second dubious timeout or interface error on every
further one steps the mode down (rule 1 keeps the errors) until PIO.

SPEED_DOWN lowers, in order: the SATA link speed (SControl SPD, applied by the
next hardreset), then one UDMA mode (`ATA_DNXFER_DMA`), then UDMA2
(`ATA_DNXFER_40C`); FALLBACK_TO_PIO (after two steps) switches DMA off, except
on a SATA disk. Each step costs a reset and the new mode's programming.
A PIIX/ICH unit running multiword DMA (fx-piixmwdma) steps from MWDMA2 to
MWDMA1, then (40C changes nothing) to PIO; as in Linux, a UDMA unit never
steps down to MWDMA (`ATA_DNXFER_DMA` refuses to empty the UDMA mask).
CiukiOS limits: the PIO speed-down mask remains fixed (PIIX/ICH restores its
negotiated PIO mode; other families retain firmware PIO), and a
firmware-kept UDMA mode or an add-in controller's clock-dependent timing cannot
be lowered (only switched off). A PATA chipset reprogram after publication is
allowed to EH alone (channel mutex, own engine stopped, each shared PCI field
read-modify-written with interrupts off), as Linux serializes `piix_set_dmamode`
with `piix_lock` rather than idling the other channel.

## Native SATA (`sata_native.c`, `sata_controller.c`)

`execute()` records the failed command's class as the donor interrupt handler
does: AHCI from PxIS (TF_ERR device error with the result taskfile from
PxTFD; UNK_FIS, HBUS, IF_ERR, PHY/connect changes ask a reset; the
`PORT_IRQ_FREEZE` bits freeze), Promise from the packet status bits
(`pdc_error_intr`), SiI and the BMDMA controllers from the DMA Error bit; a
deadline is a timeout. A device error is revalidated after `sata_thaw` (the
libahci engine restart) without a reset; a frozen port goes through
`sata_recover` (stop, hardreset with the link speed limit, softreset, IDENTIFY,
transfer mode) with the 5 s cool-down and `ATA_EH_DEV_TRIES`; a unit out of
tries is disabled and the port stops with it when no unit is left. A lost
device and a master that cannot be stopped keep the existing containment.

## What the upper layer receives

The failed request returns `-FS_EIO`; `ata_device.eh` holds what
`ata_gen_ata_sense` would put in the sense buffer (sense key, ASC, ASCQ, the
failing LBA for SFF) plus the class, and a bounded record is logged:
`[ata%u] eh unit=%u command=%02x status=%02x error=%02x class=%s cause=%s
lba=%llu sense=%x/%02x/%02x action=%s retry=%u category=%d count=%u`. Later
requests get `-FS_EQUARANTINED` only from a disabled unit or a contained
channel. Round 2: a multi-sector request with one bad sector completes the
sectors before it and fails the rest, as sd/sr report it (below).

## Adaptations

1. **f1-92 one-shot PIO repeat superseded.** A DMA failure is retried in its
   mode after EH and the mode changes only by the speed-down rules; a
   persistent bus-master Error (`AC_ERR_HOST_BUS`) is never sped down, as in
   libata (decision 1 of the report).
2. **Writes are retried** after recovery (libata `ATA_QCFLAG_IO`; sector
   writes are idempotent, as f1-92 already accepted); `sata-libata.md`'s "an
   uncertain write ... never replayed" no longer applies to writes; FLUSH
   follows `ata_eh_maybe_retry_flush` (decision 2).
3. A stale ERR from the failed command is accepted at the next selection
   (`ata_dev_select` waits only for BSY/DRQ).
4. The reset's unit mask is what discovery found (`ata_devchk` is for ports
   never probed); signatures are logged, the revalidation decides.
5. Firmware-only PIO skips SET FEATURES; negotiated PIIX/ICH PIO with IORDY
   restores it by bounded polling (fx-vmdma Round 2). SET MULTIPLE follows
   a reset.
6. A changed device (ENODEV) is not re-probed (no hot attach in CiukiOS): it
   is disabled after its tries.
7. A UNIT ATTENTION 06/28 consumed by `atapi_eh_clear_ua` is passed to the
   optical layer as a medium change: CiukiOS polls media by sense, not by GET
   EVENT STATUS NOTIFICATION as Linux sr does.
8. The FIFO is drained only while DRQ is valid (not BSY, ATA/ATAPI-6 7.15).
9. The ATA_SENSE status bit (sense data reporting, ACS-2) is not used: the
   1998-2004 baseline predates it.
10. ~~SATA: `sata_recover` reports a failed reset and a different device alike
    (EIO); the result LBA is not read from the D2H FIS.~~ Closed in round 2.
11. A DRQ left after the data is seen by the final poll at its deadline
    (TIMEOUT|HSM) where libata sees it at the INTRQ (HSM); same category and
    action.

## Round 2 (2026-11-28): packet commands, partial completion, read-ahead, SATA result LBA, failed reset

Lead decisions on the round-1 report: (1) Linux exactly, including the
host-bus treatment and the speed-down verdicts: `AC_ERR_HOST_BUS` is not a
category of `ata_eh_categorize_error` (only ATA_BUS, TOUT_HSM and UNK_DEV
are), so it never feeds `ata_eh_speed_down_verdict`, and FALLBACK_TO_PIO comes
only from rules 1 and 3; f1-92's root cause stays fixed (a cancelled or
out-of-budget request stops between commands with no port access); (2) writes
are retried, FLUSH only inside EH (`ata_eh_maybe_retry_flush`); (3) libata's
give-up times are accepted; (4) the vendored donors are accepted; (5) the QEMU
note below.

### Sources added (v6.12)

| File | Copied | Where |
| --- | --- | --- |
| [drivers/scsi/sd.c](https://github.com/torvalds/linux/blob/v6.12/drivers/scsi/sd.c) (now vendored, sha256 `7c6802ba...`) | `sd_completed_bytes`, its use in `sd_done` (MEDIUM ERROR, HARDWARE ERROR) | `ata_eh_good_sectors` |
| [drivers/scsi/sr.c](https://github.com/torvalds/linux/blob/v6.12/drivers/scsi/sr.c), [sr.h](https://github.com/torvalds/linux/blob/v6.12/drivers/scsi/sr.h) (vendored, `84313a3e...`, `77c3117b...`) | `sr_done` partial success and run-out capacity rule; `sr_init_command` `SCpnt->allowed = MAX_RETRIES` (3) | `ata_eh_sr_good_blocks`, `ATA_EH_SR_MAX_RETRIES`, `packet_checked`, `atapi_read` |
| [drivers/scsi/scsi_error.c](https://github.com/torvalds/linux/blob/v6.12/drivers/scsi/scsi_error.c) (`09ad1257...`, not vendored) | `scsi_noretry_cmd` (REQ_FAILFAST_DEV and passthrough requests are not retried), `scsi_eh_flush_done_q` | `eh_retry_budget`, `native_command`, `packet_eh` |
| [drivers/scsi/scsi_lib.c](https://github.com/torvalds/linux/blob/v6.12/drivers/scsi/scsi_lib.c) (`11a219d5...`, not vendored) | `scsi_io_completion`: `good_bytes` complete first, the rest fails | `blk_request_partial`, `blkreq.c` |
| [block/blk-mq.c](https://github.com/torvalds/linux/blob/v6.12/block/blk-mq.c) (`94553c3c...`, not vendored) | `blk_mq_bio_to_request`: `REQ_RAHEAD` sets `REQ_FAILFAST_MASK` | `blk_request.failfast` |
| [fs/buffer.c](https://github.com/torvalds/linux/blob/v6.12/fs/buffer.c) (`379d2f49...`, not vendored) | `__breadahead` submits `REQ_RAHEAD`; `__bread_slow` reads a buffer the read-ahead left not up to date | `cache_read_ahead`, `join_demand`, `filling` |
| libahci.c, libata-sata.c, libata-sff.c, sata_svw.c (pinned) | `ahci_qc_fill_rtf` (D2H Register FIS at `RX_FIS_D2H_REG` 0x40), `ata_tf_from_fis`, `ata_sff_tf_read` (HOB), `k2_sata_tf_read` | `sata_controller.c` `result_lba` |
| libata-eh.c, libata-core.c (pinned) | `ata_eh_reset` tries (`try == max_tries - 1`: `sata_down_spd_limit`; "reset failed, giving up"), `ata_do_eh` (disable every device), `ata_dev_revalidate`/`ata_dev_reread_id` (`-EIO` vs `-ENODEV`) | `native_reset`, `sata_recover` |

ATA/ATAPI-6 T13/1410D r3a 8.30/8.31 (READ MULTIPLE [EXT]): an error is posted
at the beginning of the DRQ block, "the data transfer shall take place,
including transfer of corrupted data", and "the contents of the Command Block
Registers following the transfer of a data block that had a sector in error are
undefined".

### Packet commands under EH (`packet_eh`)

Every packet command is a libata qc (`ata_scsi_translate`/`atapi_xlat`): a
timeout, an HSM violation or a bus-master error of a packet command freezes the
port and goes through the same session as a disk command (drain, reset,
revalidation of both units with IDENTIFY PACKET, transfer mode,
`atapi_eh_clear_ua`); the channel containment remains only where libata gives
up (a reset that never succeeds) and outside EH. `ata_eh_analyze_tf`'s rule
`(stat & (BSY|DRQ|DRDY)) != DRDY -> AC_ERR_HSM` applies to packet devices too
(a packet end with Status 00h asks a reset). CHECK CONDITION stays per request
(REQUEST SENSE under the same owner, as `atapi_eh_request_sense` makes the sense
valid). The retry budget is the SCSI midlayer's: the block layer's READ(10)
(`atapi_read`) gets sr's `MAX_RETRIES` (3) unless it is a read-ahead; every
other packet is a passthrough request (sr's ioctls and cdrom generic packets,
`sr_check_events`' TEST UNIT READY) that `scsi_noretry_cmd` never retries.
f1-92's one-shot PIO repeat of a failed packet DMA is superseded as for disks.
A packet unit that keeps failing its revalidation is disabled alone
(`ata_dev_disable`); the disk on the same cable and the channel stay.

### Partial completion

`blk_request_partial(sectors)` is the lower layer's `good_bytes`: a
`request_read`/`request_write` that fails after a prefix of its command
reached the medium (write) or the caller's buffer (read) reports it; the
request engine completes it first (`r->bytes`; a merged request wholly inside
it succeeds) and fails the rest, as `scsi_io_completion`/`blk_update_request`
do; `blkdev_request_ex` returns it as `done`. A request whose device was
disabled or changed medium meanwhile reports nothing (NOT READY 04/21 has no
information field).

- PATA and native SATA (`ata_eh_good_sectors`, `sd_completed_bytes`): only
  with a final MEDIUM ERROR or HARDWARE ERROR sense, a command longer than one
  sector, the result taskfile's LBA inside the command; the earlier commands of
  the request plus `min(LBA - start, transferred)`.
- ATAPI (`ata_eh_sr_good_blocks`, `sr_done`): a READ(10) that ends in MEDIUM
  ERROR, VOLUME OVERFLOW or ILLEGAL REQUEST with a current fixed-format sense
  (`sense[0] & 0x90`, copied as written: it also accepts 70h without VALID)
  completes the blocks before the information field's block; a failing block
  within 75 blocks of READ CAPACITY's end becomes the capacity (the run-out
  area of recorded discs).
- A DMA read through the bounce buffer copies the prefix out before EH's own
  commands reuse the bounce (PATA `command_data`, SATA `execute`, ATAPI
  `packet_checked`), as a direct DMA would have left it in the caller's pages.
- Cache: `read_run` keeps the completed sectors of a failed run cached,
  `join_fill` serves a joiner inside the completed prefix, the speculative
  prefetch keeps its completed blocks, and `write_batch` cleans the completed
  prefix of a failed multi-sector write and leaves the failing sector and the
  rest dirty for fx-dosclose's fault rules.

### Read-ahead (`REQ_RAHEAD`)

A read is failfast when it is speculative (`BLK_SPECULATIVE`, the cache
prefetch) or carries `BLKDEV_FAILFAST` (`cache_read_ahead`'s run: the sectors
after the demanded one are read-ahead, as `__breadahead` submits them); a
request a logical provider executes for it stays failfast. The transports
(`eh_retry_budget`, `native_command`, `atapi_read`) still run EH for it
(revalidation, reset, speed-down records) but never retry the command
(`scsi_noretry_cmd`: libata completes a failed qc with CHECK CONDITION, and
REQ_FAILFAST_DEV forbids the retry). The demand side follows `__bread_slow`:
after a device error of the run on an unchanged medium and cache epoch,
`cache_read_ahead` reads the demanded sector alone with the full budget (a
sector inside the completed prefix is a cache hit); a demand reader that waited
on a failed read-ahead fill (`join_demand`) or block (no `io_error` is left
for it) reads the sector itself; a fill that already failed is not joined.

### SATA result taskfile and failed reset

`execute()` reads the failed command's result LBA when the device ended it
with ERR or DF (`fill_result_tf` -> `qc_fill_rtf` for every failed qc): AHCI
from the D2H Register FIS of the received-FIS area (`PxFB` = table + 1024,
offset 40h, `ata_tf_from_fis` bytes 4-10; Status/Error keep PxTFD, the HBA's
copy of the same FIS fields); SFF-style ports with `ata_sff_tf_read` (high
bytes with HOB in Device Control); ServerWorks with `k2_sata_tf_read` (16-bit
registers, HOB in the high byte). No NCQ is enabled (one command slot), so
there is no SDB FIS or NCQ Command Error log (`ata_eh_read_log_10h`) to read.
The LBA goes to the sense information (`eh.lba`), the `lba=` field of the
record and partial completion.

`sata_recover` now tells its outcomes apart as `ata_eh_recover` does:
`SATA_RESET_FAILED` (stop/hardreset/softreset failed), `SATA_CHANGED` (after a
good reset a packet signature or another serial, model, capacity or LBA48 size:
`ata_dev_same_device`, `-ENODEV`), `-FS_EIO` (IDENTIFY or transfer mode failed:
`-EIO`). `native_reset` runs `ata_eh_reset`'s four tries with the 10/10/35/5 s
deadlines, waits out a failed try's deadline and lowers the link speed limit
before the last try; after the fourth failure "reset failed, giving up":
`ata_do_eh` disables every device of the port, i.e. the port containment. A
changed device gets "just one more chance" (`ata_eh_handle_dev_fail`) and is
then disabled (no re-probe, adaptation 6); a failed IDENTIFY consumes
`ATA_EH_DEV_TRIES`. The SFF transport already distinguished them
(`eh_revalidate` ENODEV/EIO, `eh_reset` failure -> containment).

### Round-2 adaptations

12. `transferred` of `sd_completed_bytes` uses the transport's real residual:
    a PIO command counts the DRQ blocks that crossed the bus without ERR. libata
    leaves the residual 0 ("we assume the whole buffer transferred") and reads
    an ERR|DRQ block of a READ MULTIPLE as junk; CiukiOS does not read a block
    posted with ERR (ATA-6 8.30: its data may be corrupted and the registers are
    undefined after it), so those sectors are not completed. A DMA command
    counts all of its sectors, as libata.
13. `sr_done` aligns the failing sector down to the first bio's size (at least
    four 512-byte sectors): a CiukiOS 2048-byte block is that minimum, so no
    further alignment applies.
14. `cache_read_ahead` issues the demanded sector and its read-ahead as one
    failfast command where Linux would merge a non-failfast bio with failfast
    ones (`RQF_MIXED_MERGE`, failing only the failfast part); after a device
    error the demanded sector gets its own full-budget read: the same outcome
    for the demanded sector, one more command.
15. On a native SATA port with two units (PATA bridge) a changed peer found
    after a reset still counts against the failed unit's tries (round 1).

## Not covered (remaining gaps)

- ~~ATAPI packet commands keep their f1-92/containment handling~~ (round 2:
  under EH). ~~Readahead gets the full retry budget~~ (round 2: failfast).
- A PIO READ MULTIPLE error posted with DRQ set (ATA-6 8.30): libata reads the
  block and resets only when BSY|DRQ persists; CiukiOS ends the command at the
  ERR without reading the block, so the revalidation's IDENTIFY meets DRQ and
  the session resets the channel once more; the request outcome is the same
  (MEDIUM ERROR, unit kept). Only PIO transfers (after a fall back to PIO or on
  PIO-only drives) can meet it.
- Worst-case latency grows with the retries: a drive that times out on every
  command is disabled after about two minutes, a drive stuck BSY through every
  reset is contained after about 100 s (was 30 s); a CD that hangs every
  command is disabled after its revalidation tries instead of quarantining the
  channel at once.
