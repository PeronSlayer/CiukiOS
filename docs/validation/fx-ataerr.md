# fx-ataerr: ATA/SATA error handling per request

Directive: [fx-ataerr](../directives/fx-ataerr.md). Rules and sources:
[docs/design/ata-error-handling.md](../design/ata-error-handling.md).
Implementation and host evidence 2026-11-28 (workstation `date` checked), on the
staging head `63e527766` (fx-dosclose rounds 1-2). Exact commands, exit codes
and logs: `build/codex/ataerr-report.md`.

## Host evidence: one fault class per case

"Before" = the same new tests built against the HEAD `63e527766` sources
(`git archive HEAD src third_party/linux-sata third_party/linux-pata-amd`) with
this tree's `tests/host`; the EH records are checked only where `ata_eh.h`
exists, every other check uses results, quarantine/stop state and command
counts that both trees have.

| Case (`tests/host/ata_eh_test.inc`, `ata_test ataerr`) | Before | After |
| --- | --- | --- |
| UNC on read, PIO READ MULTIPLE LBA28 and READ DMA EXT (LBA from HOB) | FAIL: request EIO, then the channel stopped and both units quarantined (DMA: PIO repeat, then quarantine) | PASS: one command, no retry, no reset, MEDIUM ERROR 11/04 with the LBA, DMA kept, neighbouring sectors and a later write/flush succeed |
| UNC on write, PIO and WRITE DMA | FAIL: quarantine | PASS: one command, unit writable |
| IDNF (persistent, transient) | FAIL: quarantine | PASS: 6 attempts then EIO with ILLEGAL REQUEST 21/00, no reset; transient succeeds on the retry |
| ABRT on READ/WRITE DMA (two, then persistent) | FAIL: PIO repeat / quarantine | PASS: success on the third attempt by DMA; persistent: EIO after 6, unit kept |
| Timeout (BSY, no INTRQ) on PIO MULTIPLE LBA48 and DMA | FAIL: quarantine | PASS: one softreset, revalidation, UDMA mode and SET MULTIPLE restored, retry succeeds (30 s + 10 s prereset + 150 ms) |
| BSY stuck through one reset; never ready | FAIL: quarantine at once | PASS: second reset try recovers and the read is retried; never ready: four tries (10/10/35/5 s), then the channel containment |
| DRQ protocol violation after the data | FAIL: quarantine | PASS: 256 words drained, one reset, retry succeeds |
| Two disks: master media error; master answers as another disk after a reset | FAIL: both units quarantined | PASS: slave untouched; the changed master disabled alone (two tries), channel kept |
| FLUSH refused by the device; FLUSH timeout | FAIL: quarantine | PASS: refused FLUSH reported once without retry; timeout: reset, FLUSH retried inside EH and by the midlayer |
| Repeated ICRC (UDMA CRC) errors on a PIIX channel | FAIL: PIO repeat, UDMA5 kept with DMA off | PASS: UDMA5 -> UDMA4 -> UDMA2 -> PIO, PIIX timing registers reprogrammed, SET FEATURES and IDENTIFY verification each step, data intact |
| ATAPI unit on the cable of a disk that is reset | FAIL: quarantine of both | PASS: IDENTIFY PACKET revalidation, UNIT ATTENTION 06/29 cleared by TEST UNIT READY + REQUEST SENSE, medium generation unchanged, disk read retried |
| Native SATA (`sata_native_test`): UNC read/write, ABRT, timeout, changed device, FLUSH timeout, repeated ICRC | FAIL (12 checks) | PASS: media error once without reset (engine restart, revalidation); ABRT and timeouts retried; changed device disabled (port stops with its only unit); FLUSH retried; link speed lowered first, then UDMA5 -> UDMA4 |

Policy units (`tests/host/ata_eh_unit_test.c`, 104 checks) cover the
classification, sense tables, the five speed-down rules with their 5/10-minute
windows, the ring, the transfer-mask selectors, ATA_EH_DEV_TRIES and the EH
command timeouts. `tests/host/ata_eh_sources_test.py` checks the constants,
tables, rules, sense tables and AHCI interrupt bits against the nine pinned
v6.12 donor files.

Existing tests whose expectations encoded the old quarantine were moved to the
libata results (each change named in the report): ATA faults/MULTIPLE/claims/
PIC masks/storage cache/add-in faults, the f1-86/f1-92 DMA matrix and early
edges, the native SATA owner test, the production probes `ata-fault` and `ata`
(blkdebug) and the guest cache probe, with their QEMU suite predicates
(`tests/suites/f1-storage.json`, `f1-fat32.json`) and runner fixtures.

## Gates

| Gate | fx-dosclose round 2 | fx-ataerr |
| --- | --- | --- |
| STORAGE NAMESPACE checks | 2169 | 2169 |
| STORAGE checks | 5107 | 5107 |
| LOG RECOVERY checks | 11200 | 11200 |
| POWER CUT checks | 4941814 | 4941814 |
| storage-transition PASS lines | 120 | 120 |
| VCACHE cuts FAT12/16/32 (both policies), mark cuts, round-2 checks | 264/176/184, 16/16, 246 | 264/176/184, 16/16, 246 |
| dos-file-api groups | 9, 0 failed | 9, 0 failed |
| Win32 close-save selection | Ran 3, OK | Ran 3, OK |
| runner + fault_arm unit tests | Ran 111, OK (4 skips) | Ran 111, OK (4 skips) |
| `tests/host/ata_chipset_run.sh`, `tests/host/sata_run.sh` | pass | pass (with the new cases) |

## QEMU check for the lead

On an image built from this branch, one QEMU at a time under the usual scope:

1. `make qemu-test-full` (f0-smoke), then `scripts/test/acceptance.sh` (acc-t23):
   unchanged results; no `[ata0] eh` record on a healthy run.
2. F1 storage: `python3 scripts/test/run.py f1-storage --case ata-fault --case
   ata-fault-blkdebug`. The blkdebug read fault on the last sector (QEMU IDE ends
   it with ERR|DRDY and ABRT) is now expected to fail that read after 6 attempts
   (`issued>=6`, `deadline_ms=180000`), with `case=sense class=device key=5
   asc=21 ascq=04`, `next_result=0` (LBA 0 reads), `channel_kept=1`,
   `case=kept ... claims=3`; no `[ata0] fault` line.
3. F1 FAT: `python3 scripts/test/run.py f1-fat32` (cache probe):
   `case=ata_error ... quarantined=0` and two `case=ata_in_service ...
   further_commands>=1 next=0 quarantined=0`.
4. IDE write fault through the round-2 path (the runner's `fault_arm` from
   fx-dosclose supports `target: boot`): a copy of the candidate
   `candidate-dosclose-lost-write` with `target: boot` and `sector:
   "marker"` on a file written on C:. Expected: per lazy-write attempt six
   `WRITE DMA` aborts (`[ata0] eh unit=0 command=ca ... class=device cause=device_error`,
   `[ata0] eh unit=0 retry=...`), then `[storage] write fault drive=C ...
   lost=1 hard_error=recorded`, no `[ata0] fault`, no `readonly
   reason=device_quarantined`, DEL/REN on C: succeed. Because QEMU reports
   every I/O error as ABRT (an unknown device error, not a media error),
   libata's rules 3/5 count them: after more than six in 5-10 minutes
   `[ata0] eh unit=0 mode=... reason=speed_down` lowers the transfer mode;
   that is the donor's behaviour, not a defect.

## Hardware check for the lead (trial machine)

A bad sector cannot be produced on demand on the trial machine's disk, so the
hardware check is a regression check of the unchanged paths plus whatever the
disk reports:

1. Boot, serial capture: `[ata0] dma mode=udma<N>` as before, no
   `[ata0] eh` record during the whole acceptance list (acc-t23 items on the
   trial machine: desktop, DOS boxes, games with their disk traffic, shutdown).
2. ScanDisk Thorough (surface scan) of C: from Windows-side Tools: completes; if
   the disk has a weak sector, the log shows `[ata0] eh unit=0 ... class=media
   lba=<n> sense=3/11/04` and the volume stays writable (no `readonly`).
3. Optical drive on its channel (CD in, read, eject, re-insert): unchanged;
   `[ata1] eh` records are not expected.
4. `ciuki-status` / disk logs: no `quarantined=1` for ata0/ata1.
