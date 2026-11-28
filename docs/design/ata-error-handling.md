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
4. **Revalidation**: after a reset every enabled unit, slave first, otherwise the
   failed unit: IDENTIFY (PACKET) with libata's EH timeouts (5/10/30 s,
   growing after each timeout of the class) and the same class, model,
   serial and capacity (`ata_dev_same_device`, `ata_dev_revalidate`).
5. **Transfer modes** for every enabled unit (`ata_do_set_mode`): the chipset
   timing only when the mode was lowered, SET FEATURES XFER with the allowed
   UDMA mode and the post-SETMODE IDENTIFY that must report it; after a reset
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
CiukiOS limits: PIO timing stays firmware programmed (no PIO step), and a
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
channel. The blkdev v1 contract has no partial completion: a multi-sector
request with one bad sector fails as a whole (Linux sd completes the bytes
before the reported LBA).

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
5. No PIO SET FEATURES (firmware PIO timing); SET MULTIPLE after a reset.
6. A changed device (ENODEV) is not re-probed (no hot attach in CiukiOS): it
   is disabled after its tries.
7. A UNIT ATTENTION 06/28 consumed by `atapi_eh_clear_ua` is passed to the
   optical layer as a medium change: CiukiOS polls media by sense, not by GET
   EVENT STATUS NOTIFICATION as Linux sr does.
8. The FIFO is drained only while DRQ is valid (not BSY, ATA/ATAPI-6 7.15).
9. The ATA_SENSE status bit (sense data reporting, ACS-2) is not used: the
   1998-2004 baseline predates it.
10. SATA: `sata_recover` reports a failed reset and a different device alike
    (EIO); the result LBA is not read from the D2H FIS (no `lba` for SATA).
11. A DRQ left after the data is seen by the final poll at its deadline
    (TIMEOUT|HSM) where libata sees it at the INTRQ (HSM); same category and
    action.

## Not covered (remaining gaps)

- ATAPI packet commands keep their f1-92/containment handling (a packet
  timeout still quarantines the channel); their CHECK CONDITION path was
  already per request.
- Linux readahead (`REQ_RAHEAD`, failfast) is not retried; CiukiOS
  speculative prefetch reads get the full retry budget.
- Worst-case latency grows with the retries: a drive that times out on every
  command is disabled after about two minutes, a drive stuck BSY through every
  reset is contained after about 100 s (was 30 s).
