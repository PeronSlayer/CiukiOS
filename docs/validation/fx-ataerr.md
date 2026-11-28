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

## Round 2 (2026-11-28)

Lead decisions and the closed items: [design, Round 2](../design/ata-error-handling.md#round-2-2026-11-28-packet-commands-partial-completion-read-ahead-sata-result-lba-failed-reset).
"Before" = this tree's tests built against the round-1 sources (HEAD
`807269020`, `git archive HEAD src third_party/linux-sata
third_party/linux-pata-amd scripts/test/iso_fixtures.py`); the round-2 tests
fall back to the round-1 API where it lacks the new calls, so they build and
fail there. Commands, exit codes and logs: `build/codex/ataerr-report.md`
(section "Round 2").

| Case | Test | Before | After |
| --- | --- | --- | --- |
| (PATA/ATAPI cases below: 23 failed checks before, round-1 cases still PASS on both trees) | | | |
| Partial completion on PATA: PIO READ MULTIPLE (8-sector blocks) and READ DMA EXT with UNC at sector 11 of 16; WRITE (PIO, DMA) with UNC at sector 6 of 8; a 300-sector DMA read with UNC at 260 (split commands); IDNF and one-sector requests | `ata_test ataerr` "round 2 partial completion" | FAIL: nothing completes | PASS: 8 (PIO: whole blocks), 11 (DMA), 5, 260 sectors complete with their data; IDNF and one sector: none |
| Read-ahead on PATA: persistent ABRT, then a one-shot timeout, on a failfast read | "round 2 read-ahead" | FAIL: 6 attempts / retried after the reset | PASS: one attempt each; the timeout still resets the channel; a demand read keeps 6 attempts |
| ATAPI READ(10) that hangs once; passthrough READ(10); read-ahead READ(10) | "round 2 ATAPI timeout" | FAIL: channel quarantined | PASS: one reset, IDENTIFY PACKET, UNIT ATTENTION cleared, medium generation kept, block-layer READ(10) retried and correct; passthrough and read-ahead fail once without retry; disk and channel in service |
| ATAPI MEDIUM ERROR after the first DRQ phase (15 whole blocks) with the information field at 215, at 220 (beyond what moved) and at 975 of 1000 | "round 2 ATAPI MEDIUM ERROR" | FAIL: nothing completes, capacity unchanged | PASS: 15 blocks complete (bounded by the phases), capacity trimmed to 975 in the run-out area |
| ATAPI DMA READ(10) ending in MEDIUM ERROR after 3 blocks, bounce and direct | `atapi_dma_test.inc` (default `ata_test`) | FAIL | PASS: 3 blocks complete through both paths, DMA kept |
| ATAPI DMA bus-master error (status 40h and 00h); stuck BSY under DMA | `atapi_dma_test.inc` 5, 6 | old f1-92 PIO repeat / channel quarantine | PASS: AC_ERR_HOST_BUS revalidation, DMA kept and never slowed, passthrough not retried, sr READ(10) 4 attempts then success by DMA once the error is gone; status 00h adds HSM and a reset; a CD that hangs every command is disabled alone |
| ATAPI timeouts and protocol violations of every kind (`atapi_test.inc` fault loop, TEST UNIT READY, READ(10), READ CD) | default `ata_test` | channel quarantine (old expectation) | PASS: EH; a drive that fails every command is disabled alone after its tries; a reset that never succeeds still contains the channel (power-fence cases kept) |
| Read-ahead cache fill ending in MEDIUM ERROR (optical, 32 blocks) | `atapi_test.inc` cache fills mode 1 | FAIL | PASS: 15 blocks cached from the partial READ(10), demanded block a hit, capacity rule applied |
| Native SATA: media error at LBA 20 of a 32-sector read/write (15-sector commands); read-ahead ABRT/timeout; a reset failing once, three times, always; a swapped drive | `sata_native_test` "round 2 native SATA" (and the round-1 group's swapped-drive and give-up counts) | FAIL, 15 checks: no prefix, no sense LBA, retried read-ahead, a failed reset spent as revalidation tries (3 resets, no wait, no link step), a swapped drive given three tries | PASS: 20 sectors complete, sense LBA 20; failfast: one attempt, EH still runs; reset retried after 10 s, link speed lowered before the 4th try, port contained after 4; swapped drive: two resets then disabled (ENODEV) |
| SATA controller models (106 port exercises: AHCI, ICH, NV, Promise, SiI, SiS, ServerWorks, ULi, VIA): bad sector in PIO/DMA LBA28/LBA48 reads and writes; changed identity; failed reset | `sata_controller_test` | FAIL, 1271 checks: no result LBA (848), no prefix out of the bounce on hardware reads (244), `-FS_EIO` for a changed device (106) and for a failed reset (73) | PASS: result LBA from the D2H FIS (AHCI), HOB taskfile or 16-bit ServerWorks registers; 5 sectors before the bad one in the caller's buffer or on the medium; `SATA_CHANGED`, `SATA_RESET_FAILED` |
| Request engine: prefix of a failed read/write, split commands, merged requests, no queue, disabled device; failfast flags | `test_blkreq` | does not build (no `blkdev_request_ex`, `blk_request_partial`, `blk_request_failfast`) | PASS |
| Cache: completed prefix cached, demand read after a failed read-ahead (not after a medium change), write-back prefix clean and the rest dirty, a demand reader waiting on a failed read-ahead | `test_cache` | does not build (same API) | PASS |
| Prefetch: speculative reads failfast, the blocks before a bad sector cached | `test_cache_adaptive` | does not build (same API) | PASS |
| Policy units `ata_eh_good_sectors`, `ata_eh_sr_good_blocks` | `ata_eh_unit_test` | — (new functions) | PASS, 130 checks in all |
| Donor oracle: sd.c, sr.c, sr.h vendored and pinned; libahci/ata_tf_from_fis/ata_sff_tf_read/k2_sata_tf_read, ata_eh_reset tries, ata_dev_reread_id | `ata_eh_sources_test.py`, `sata_sources_test.py` | — | PASS: 14 donor pins, 86 checks; 30 SATA pins |

### QEMU check for the lead (round 2)

On an image built from this branch, one QEMU at a time under the usual scope,
after the round-1 items above (which keep their expectations: the probes read
one sector, so partial completion does not change them):

1. `make qemu-test-full`, then acc-t23: unchanged; on a healthy run no
   `[ata0] eh` / `[ata1] eh` record and no `case=sense` change for the CD.
2. Optical read fault, if the runner can attach blkdebug to the CD image (as
   `fault_arm` does for the boot disk): an EIO on one block of a file on the
   CD. QEMU answers an I/O error other than "no medium" with CHECK
   CONDITION ILLEGAL REQUEST 21/00 (`hw/ide/atapi.c` `ide_atapi_io_error`)
   and no information field, so sr's rule completes no block of that
   READ(10): the file read fails without an EH retry (CHECK CONDITION is per
   request), `[optical] media ... stage=sense key=05 asc=21` appears, and
   there is no `[ata1] fault` and no `quarantined=1`; the next read of
   another file on the CD succeeds.
3. Partial completion on the boot disk: the fx-dosclose `fault_arm` write
   fault with `target: boot` on a sector in the middle of a multi-sector
   lazy write. QEMU reports ABRT (not a media error), so the sense is
   ILLEGAL REQUEST and no prefix completes: the write-back keeps the whole
   run dirty and goes on in fx-dosclose's isolate mode, as before round 2.
   A real disk's UNC is what exercises the prefix (host evidence above).

### Hardware check for the lead (round 2)

Regression items on the trial machine, besides the round-1 list: the optical
drive's normal use (insert, browse, copy a file, eject, re-insert, an audio
CD) with no `[ata1] eh` record and no channel stop; a scratched disc, if one
is at hand, now shows `[optical] media ... stage=sense key=03` for the bad
blocks and keeps the drive (and the disk on the same channel) in service,
where before an unreadable block that hung the drive quarantined the channel.

### Gates (round 2)

| Gate | Round 1 | Round 2 |
| --- | --- | --- |
| STORAGE NAMESPACE / STORAGE / LOG RECOVERY / POWER CUT checks | 2169 / 5107 / 11200 / 4941814 | 2169 / 5107 / 11200 / 4941814 |
| storage-transition PASS lines | 120 | 120 |
| full host filesystem suite (`scripts/test/host_fs_tests.sh`) | `--vcache` only | all 95 groups PASS (81 in the first run, stopped by its 1-hour cap during `defrag` on a loaded host; the remaining 14 resumed with the passed groups skipped) |
| VCACHE cuts FAT12/16/32 (both policies), fx-dosclose mark cuts, round-2 checks | 264/176/184, 16/16, 246 | 264/176/184, 16/16, 246 |
| dos-file-api groups | 9, 0 failed | 9, 0 failed |
| persistent saves PASS lines | 66 | 66 |
| Win32 close-save selection | Ran 3, OK | Ran 3, OK |
| runner + fault_arm unit tests | Ran 111, OK (4 skips) | Ran 111, OK (4 skips) |
| `tests/host/ata_chipset_run.sh` / `tests/host/sata_run.sh` | pass | pass (14 EH donor pins, 86 oracle checks, 130 policy checks; 30 SATA pins) |
