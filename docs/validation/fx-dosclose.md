# fx-dosclose: DOS close after a failed lazy write

Directive: [fx-dosclose](../directives/fx-dosclose.md). Research and
implementation 2026-11-27 (workstation `date` checked), on the integration head
`a83b8efa5` (fx-vcache, fx-vcachefix, fx-quiesce, fx-w32wake). The rules are in
the design amendment [Delayed write errors at close](../design/fat-metadata-write-behind.md#delayed-write-errors-at-close-fx-dosclose);
host commands, exit codes and the QEMU case for the lead are in
`build/codex/dosclose-report.md`.

## The defect

fx-vcachefix (decision 1 of its report): `INT 21h 3Eh`
(`src/kernel/vm/dos_file.c`), the FCB close (`dos_file_fcb.inc`) and the unified
IFS close (`dos_unified_ifs.c` `do_close`) kept the DOS handle whenever
`dos_storage_close_status` returned the device's recorded lazy-write error
(`cache_completion` reports the per-device `s->error`, kept until the volume is
remounted). Measured on HEAD sources with the new host test
(`build/codex/dosclose-before-dos.log`, `dosclose-before-win32.log`):

- the close of a file committed with 68h before the failure (unrelated) raised
  INT 24h and kept its handle;
- the owner's close raised INT 24h with Retry allowed (AH=18h) and a *read*
  fault cause (DI=0Bh), and the handle stayed open: the file stayed in use;
- the IFS close of the owner kept its slot and SFT count (1) with Retry armed;
  the IFS close of the committed file reported error 30 with INT 24h;
- a Win32 `CloseHandle` of a file flushed (FlushFileBuffers) before the failure
  returned 1117.

## Sources

Microsoft MS-DOS 4.0 source, MIT licence
(https://github.com/microsoft/MS-DOS/tree/main/v4.0/src/DOS), read 2026-11-27:

- `HANDLE.ASM` 141–152, `$CLOSE`: `FreeJFN:` ... `MOV BYTE PTR ES:[DI],0FFh ;
  release the JFN` (144), `invoke DOS_Close` (149), "DOS_Close may return an
  error. If we see such an error, we report it but the JFN stays closed because
  DOS_Close always frees the SFT!" (151–152).
- `CLOSE.ASM` 99–102 (`CALL Free_SFT ; dec ref count or mark as busy` before
  any disk work), 123 ("File clean or device does not get stamped nor disk
  looked at"), 131–136 (directory read failure: `MOV AL,error_access_denied`,
  `JMP CloseFinish ; pretend the close worked.`), 234–237 (`invoke FLUSHBUF`,
  error 5 on failure), 240–264 (`CloseFinish` frees the SFT), 273–287
  (`FREE_SFT`).
- `BUF.ASM` 626–631 (`FlushBuf` returns carry only "if user FAILed" INT 24h),
  650–662 (`CHECKFLUSH`: `JC LEAVE_BUF ; Leave buffer marked free (lost).`),
  676–702 (`BufWrite`: `Free, in case write barfs`; `[ALLOWED]` Retry + Fail,
  Ignore for data buffers).
- `DISK2.ASM` 136–151 (`DWRITE`: `invoke HARDERRRW`, Retry repeats the write,
  Fail returns carry, Ignore none).
- `FCBIO.ASM` 197–251 (`$FCB_Close`: FCB date/time/size into the SFT,
  `invoke DOS_Close`, zero-count SFT blasted, AL=FFh on error).

FreeDOS kernel, the CiukiDOS base (`third_party/freedos/kernel-master`, upstream
https://github.com/FDOS/kernel):

- `kernel/dosfns.c` 761–776 `DosClose`: "We must close the (valid) file handle
  before any critical error may occur, else e.g. ABORT will try to close the
  file twice" then `p->ps_filetab[hndl] = 0xff;`; 709–725 `DosCloseSft` hands a
  redirector SFT to `REM_CLOSE`.
- `kernel/fcbfns.c` 605–631 `FcbClose`: `DosSetFtimeSft(...)` at every close,
  then `DosCloseSft`.
- `kernel/entry.asm` 707–714 `CriticalError`: "Check for retry and force fail
  if not ok".

Ralf Brown's Interrupt List (checked 2026-11-27):

- INT 21h AH=3Eh, https://www.ctyme.com/intr/rb-2782.htm: "if the file was
  written to, any pending disk writes are performed, the time and date stamps
  are set to the current time, and the directory entry is updated"; error 06h
  listed.
- INT 21h AH=10h, https://www.ctyme.com/intr/rb-2575.htm: AL=00h/FFh; "a
  successful close forces all disk buffers used by the file to be written and
  the directory entry to be updated".
- INT 2Fh AX=1106h, https://www.ctyme.com/intr/rb-4310.htm: "SFT updated
  (redirector must decrement open count ...)".

Microsoft:

- Windows 95 DDK, `FS_CloseFile`, https://techshelps.github.io/MSDN/WIN95DDK/HTML/S309E.HTM:
  "This routine handles the Win32 function: CloseHandle(); and INT 21h
  functions: 10h, and 3Eh"; `CLOSE_HANDLE` "Ordinary close, flush buffers";
  `ir_error` the status. Silent on the handle after an error.
- `CloseHandle`, https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-closehandle:
  "CloseHandle invalidates the specified object handle"; failure is zero plus
  `GetLastError`.
- System error codes, https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--0-499-
  and https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--500-999-:
  `ERROR_WRITE_FAULT` 29, `ERROR_LOST_WRITEBEHIND_DATA` 596 ("{Delayed Write
  Failed} ... The data has been lost", NT's asynchronous report; comparison).
- Windows 98 Resource Kit (owner's extraction, read-only): ch. 10
  `wrkc10_7.htm` (VFAT lazy write, IFSMGR receives all INT 21 calls),
  `wrkc10_6.htm` "How Win.com Determines Improper Shutdown" (clean bit cleared
  while VFAT writes; ScanDisk at the next start; hard sector error leads to a
  surface scan), `wrkc10_9.htm` (Disable write-behind caching).

Not found in primary sources: how Windows 98 VFAT/VCACHE reports a lazy-write
failure to the program that wrote the data, and when it clears it. The Resource
Kit and the DDK pages above do not describe it.

## Decision and implementation

See the design amendment. In short: a description records the device's
accepted count after its own change; a recorded lazy-write error reaches only a
close whose change was not durable, once; the DOS handle (JFN/SFT, FCB SFT, IFS
slot and SFT count, native handle) is retired before the report; the handle
close reports INT 24h write fault with Fail only (AH=09h, DI=0Ah, 59h=29,
Retry treated as Fail, 83 returned); clean closes write nothing; native and
Win32 closes use the same ownership rule; the device error, the revoked volume
and the FAT[1] in-use mark stay (ScanDisk at the next start).

## Host evidence

| Test | Before (HEAD sources) | After |
| --- | --- | --- |
| `dos_file_api_test --dosclose-unrelated` (3Eh, FCB, 45h duplicate, unrelated first) | FAIL: committed file's close raised INT 24h, handle kept | PASS |
| `dos_file_api_test --dosclose-owner` (owner first) | FAIL: owner close AH=18h DI=0Bh, handle still open | PASS |
| `dos_file_api_test --dosclose-ifs-unrelated` (2F/1106h) | FAIL: committed file's close error 30 with INT 24h | PASS |
| `dos_file_api_test --dosclose-ifs-owner` | FAIL: owner slot kept, SFT count 1, Retry armed, error 30 | PASS |
| `close_save_backend` pass 6 (Win32/native) | FAIL: flushed file's `CloseHandle` 1117 | PASS |

Exact commands and the regression suites are in the report.

## Round 2: volume survives a write fault

Lead decisions of 2026-11-27 23:55 (directive, round 2): follow Windows 98 for
the volume after a lazy-write error (decision 1), one INT 24h with Fail only at
close (decision 2, unchanged), the conservative report window kept (decision
3). Implementation 2026-11-28 (workstation `date` checked). Rules:
[Write faults after round 2](../design/fat-metadata-write-behind.md#write-faults-after-round-2-fx-dosclose-round-2).

### Sources (round 2)

- Windows 98 Resource Kit (owner's extraction, read-only, paraphrased): ch. 10
  `wrkc10_1.htm` (a disk read/write error during normal operation sets the
  flag for real-mode ScanDisk with a surface scan at the next start; the
  system keeps running), `wrkc10_6.htm` "Hard Sector Error" (the FAT[1]
  hard-error bit; ScanDisk with a surface test at startup; separate from the
  clean-shutdown bit), `wrkc10_5.htm` "Using ScanDisk" (Thorough checks the
  physical surface for bad sectors).
- Microsoft FAT specification 1.03, FAT[1] ClnShutBitMask/HrdErrBitMask
  (already in the design table MS7).
- MS-DOS 4.0 `BUF.ASM`/`DISK2.ASM` (round 1 list): a failed buffer is reported
  once and left free (lost); no sticky error.
- Windows 95 DDK (https://techshelps.github.io/MSDN/WIN95DDK/HTML/S352C.HTM,
  VCache services: `VCache_Register` registers a buffer discard function;
  https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2F85.HTM, "About Port
  Drivers": adapter-level error recovery and logging belong to the port
  driver; https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2F56.HTM and
  https://techshelps.github.io/MSDN/DNWIN95/HTML/S678E.HTM, IOS and the block
  I/O subsystem: no retry or lazy-write error statement). Read 2026-11-28.
- QEMU, for the runner feature: "block: Allow changing bs->file on reopen"
  (Alberto Garcia, pulled by Kevin Wolf 2021-06-30,
  https://lore.kernel.org/all/20210630160206.276439-15-kwolf@redhat.com/,
  with iotest 245 inserting a filter between a format node and its file node
  by `blockdev-reopen`); "blkdebug: Add @iotype error option" (QEMU 4.1,
  https://patchew.org/QEMU/20190410205715.2209-1-mreitz@redhat.com/20190410205715.2209-4-mreitz@redhat.com).

Not found: the retry count of a failed VCACHE/VFAT lazy write, whether its data
is discarded, and how Windows 98 bounds the delivery of the failure to programs
(decision 3: the report window stays conservative; the design says so).

### Device drivers checked

| Driver | Failed data command | Round-2 path reachable |
| --- | --- | --- |
| USB mass storage (`usb_storage.c` 752-768, fx-17) | CHECK CONDITION with sense: the request fails with `-FS_EIO`, the medium stays mounted (Linux sd model) | yes |
| Parallel ATA (`ata.c` 326-345 `failure`) | the whole channel is stopped and both devices quarantined after any issued failure (a DMA failure first retries once by PIO, `ata.c` 296-323) | no: quarantine, the mark cannot be written, sticky revocation |
| Native SATA (`sata_native.c` 270-280) | a failed write quarantines the port and stops the channel | no |
| Host fixtures (`fake.c`, `dos_file_api_test.c`, close-save backend) | per request | yes (host evidence below) |

Note 2026-11-28: fx-ataerr ([design](../design/ata-error-handling.md),
[validation](fx-ataerr.md)) replaces the ATA and native SATA rows: a failed
data command now fails per request as Linux libata does, so the round-2 path
is reachable on IDE/SATA disks too.

### Host evidence (round 2)

"Before" = the same new tests compiled against HEAD `5e7e2869c` (round 1) sources exported read-only.

| Test | Before (round 1 sources) | After |
| --- | --- | --- |
| `dos_file_api_test --dosclose-unrelated` / `--dosclose-owner` (write-fault policy, one data sector never takes a write) | FAIL: `DEL` (41h) of the owner's file raises INT 24h, volume read-only | PASS: owner close reported once, delete/rename from DOS (41h/56h) and native succeed, FAT[1] clean and hard-error bits clear in both copies |
| `dos_file_api_test --dosclose-ifs-unrelated` / `--dosclose-ifs-owner` | FAIL: IFS 1113h delete error 29 with INT 24h, volume read-only | PASS: IFS delete and native rename succeed |
| `close_save_backend` pass 7 (Win32/native, write-fault policy) | FAIL: DeleteFile path of the owner's file -5 (EIO) | PASS: CloseHandle 1117 once for the owner, unrelated closes clean, DeleteFile/MoveFile paths succeed, volume writable, sector lost=1 |
| `test_vcache` round 2 groups (FAT12/16/32) | new cache API (not buildable on round 1) | PASS, checks=246: transient fault (mark durable before the retry, no owner report), persistent fault (3 attempts, mark before the frontier goes on, old bytes kept, owner told once, drained errors=1), explicit commit, 16 cuts during the mark per FAT16/FAT32 (no cross-link, real ScanDisk repair), FAT12 and failing-flush keep the revocation; next start runs ScanDisk Thorough |
| `test_storage` `failure_survives` | (round 1 expected revocation) | PASS: FAT[1] hard error before the retry, volume writable, sector abandoned, clean shutdown keeps the hard-error bit |

Gate counts (same harnesses as fx-vcache/round 1, unchanged or higher):

| Gate | Round 1 | Round 2 |
| --- | --- | --- |
| STORAGE NAMESPACE checks | 2169 | 2169 |
| STORAGE checks | 5073 | 5107 |
| LOG RECOVERY checks | 11200 | 11200 |
| POWER CUT checks | 4941814 | 4941814 |
| storage-transition PASS lines | 119 | 120 |
| VCACHE cuts FAT12/16/32 (default policy) | 264/176/184 | 264/176/184 |
| VCACHE cuts FAT12/16/32 (storage write-fault policy) | n/a | 264/176/184 |
| Cuts during the hard-error mark FAT16/FAT32 | n/a | 16/16 |

The canonical `writeback` group's CPU-time bound (mean ≤ 1 ms per 64 KiB append)
failed once with the host at load 18-19 from other lanes; under that load the
round 1 sources measured 997 µs and 1248 µs, this tree 926 µs and 1190 µs; at
load 10.8 this tree passed with 716 µs (round 1 record: 684 µs). Exact commands
and logs: `build/codex/dosclose-report.md`, Round 2.

## Round 3: retry policy, lost metadata, QEMU case

Lead decisions of 2026-11-28 11:45 (directive, round 3). Implementation
2026-11-28 (workstation `date` checked). Rules:
[Round 3: retry policy and lost metadata](../design/fat-metadata-write-behind.md#round-3-retry-policy-and-lost-metadata-fx-dosclose-round-3).

### Sources (round 3)

- Linux v6.12 (`https://raw.githubusercontent.com/gregkh/linux/v6.12/<path>`,
  read 2026-11-28): `include/linux/libata.h` (`ATA_EH_DEV_TRIES = 3`),
  `drivers/ata/libata-eh.c` (`ata_eh_recover`, `ata_eh_handle_dev_fail`,
  `ata_eh_worth_retry`, `ata_eh_analyze_tf`, `ata_eh_qc_complete`,
  `ata_eh_qc_retry`, `ata_eh_finish`), `drivers/scsi/sd.h`
  (`SD_MAX_RETRIES 5`), `drivers/scsi/sd.c` (`cmd->allowed =
  sdkp->max_retries`), `drivers/scsi/scsi_error.c`
  (`scsi_cmd_retry_allowed`, `scsi_check_sense` `MEDIUM_ERROR`). Design
  table LX1-LX6.
- FreeCOM (the CiukiDOS shell base, unpatched here: `third_party/freedos/
  unified/ciuki/patches` touches neither file): `criter/criter.asm` (the
  prompt lists Abort and only the allowed actions, `??allowFail` from AH bit
  3; a key that is not offered rings and is read again, `?inputError`),
  `strings/DEFAULT.err` (`(A)bort`, `(F)ail`, `KEYS_ABORT: aA`,
  `KEYS_FAIL: fF`), `lib/cmdinput.c` `KEY_ESC` (clears the command line).
- FreeDOS kernel (`third_party/freedos/kernel-master`): `kernel/entry.asm`
  `CritErr10`-`CritErrAbort` (a disallowed Retry or Ignore becomes Fail, a
  disallowed Fail becomes Abort; Abort terminates the current process with
  4C00h, the self-parented check is disabled as in MS-DOS),
  `kernel/task.c` `return_user` (a self-parented PSP keeps its memory and
  files and resumes at its own INT 22h address).

### DOS Box E: on the USB stick (code reading)

`src/kernel/vm/dos_file_vm.c` `unified_mount_view` maps guest E: (guest 4) to
`dos_e_drive`: the first native drive D:-Z: with `VFS_DRIVE_REMOVABLE` (else a
mounted optical drive). For a user DOS Box (not the system identity) the map
is `dfv2_ifs_map_host` with the user's gate, whose read-only flag is
`!t->subject || fat->readonly || (ro volume && !writable)`
(`dos_unified_ifs.c` 65-76). Mutations then pass the native policy:
`security_policy.c` gives a removable volume's tree `POLICY_REMOVABLE`, which
allows changes for every non-guest subject (only the volume root itself
cannot be removed or renamed). Result: **E: is writable** in the case's DOS Box
when the stick is the first removable drive, it mounted writable
(`[storage] removable drive=X mode=rw`, the case's optional `stick` step) and
the session user is not Guest; read-only when the user is Guest, when the FAT
volume mounted read-only, or in a conformance-media VM (E: is then the fixed
D48 provider, mapped read-only).

### Host evidence (round 3)

"Before" = the scenario compiled against HEAD `43c3373a7` (round 2) sources
exported read-only (old API only, `build/codex/dosclose3-r3-probe.c`).

| Test | Before (round 2 sources) | After |
| --- | --- | --- |
| Directory sector given up (3 attempts per phase), then 3x the cache's slot count of reads of other sectors, FAT16/FAT32 | FAIL: the directory sector is re-read from disk (old image) and `stat` of the new file returns -2 | PASS: the session's image is served, the entry stays visible, volume writable |
| `test_vcache` round 3 `fault_metadata_resident` (FAT16/32) | new API | PASS: dir sector `resident=1` survives pressure, disk keeps the old bytes, a lost file-data sector is not kept (re-read = disk bytes, owner told -5 once), a later successful directory write ends the residency, next start ScanDisk Thorough |
| `test_vcache` round 3 `lost_bound` (FAT16/32, 256 KiB cache: bound 43) | new API | PASS: 43 resident sectors survive pressure, a clean unmount releases them, the 44th loss is sticky (`overflow`, read-only revocation), `cache_invalidate` releases them |
| `tests/host/test_runner_fault_arm.py` | case refused by the runner (`assertions no-revocation: from names a step`) | PASS (14 tests): the case validates as a whole, answer keys f/a/esc, abort path requires `aborted`, waits match the kernel's `resident=` format |

Gate counts (unchanged from round 2):

| Gate | Round 2 | Round 3 |
| --- | --- | --- |
| STORAGE NAMESPACE checks | 2169 | 2169 |
| STORAGE checks | 5107 | 5107 |
| LOG RECOVERY checks | 11200 | 11200 |
| POWER CUT checks | 4941814 | 4941814 |
| storage-transition PASS lines | 120 | 120 |
| VCACHE cuts FAT12/16/32 (both policies) | 264/176/184 | 264/176/184 |
| Cuts during the hard-error mark FAT16/FAT32 | 16/16 | 16/16 |
| `writeback` CPU audit mean/max µs | 716/4242 | 679/3664 |
| filesystem groups (`host_fs_tests.sh`) | n/a | 95/95 |

## fx-dosclose4: QEMU run e530d946 on the USB stick

Directive fx-dosclose4 (lead scratch). Analysis and host tests 2026-12-25
(workstation `date` checked) on `f718ffe07`. Run analysed: suite
`tests/suites/fx-dosclose.json`, image `c049471d…` (commit `abd665a65`), run
`fx-dosclose/e530d946`, failed at step `recorded` (120 s). Host commands, exit
codes and logs: `build/codex/dosclose4-report.md`.

### What the run shows

`serial.log` lines 1182-1241: every barrier around the append is run by the
DOS VM task, `task=dosvm#95`. The armed sector (`lba=176`, the only data
sector of the 104-byte `F00000.TXT`) fails three times
(`command_error ... errors=1..3`), then the barrier returns
`bytes=512 error=-5` (52429-52487 ms) followed by a successful one; then
three more failures (`errors=4..6`) and again `error=-5` then 0 (52499-52542
ms). The storage writer's next pass prints one record, line 1241:
`write fault drive=E disk=4294967295 faults=6 lost=2 hard_error=recorded
scope=sector fallback=lost resident=0`. No `faults=1 lost=0 ... fallback=retry`
record exists.

### Cause (code reading, reproduced on the host)

1. The stick is a removable volume, so write-behind is off by default:
   `fat.c` `lazy_allowed` (528-532) requires
   `!v->removable_trusted || p->removable_write_behind`, and
   `system_perf_default` sets `removable_write_behind` to 0. This follows
   Windows 98: the Resource Kit makes removable write-behind an option to
   select ("Select the Enable write-behind caching on all removable disk
   drives check box", ch. 26, `wrkc26_4.htm`), and with write-behind disabled
   "When a program indicates that data is written to the disk, the data is on
   the disk and not in a cache waiting to be written to the disk" (ch. 10,
   `wrkc10_9.htm`). Project record: `docs/design/win98-class-resource-
   management.md` ("CiukiOS keeps write-through for safety").
2. Each DOS write's FAT transaction therefore publishes durably before the call
   returns (`fat.c` 667 `transaction_publish(v,!v->write_behind)` →
   `transaction_durable` → `cache_barrier_record`), in the caller's task.
3. An explicit durability request retries at once (design rule 5, R3-1):
   `cache.c` `barrier_run` 2302 and 2321,
   `if (e && explicit && s->marked && fault_absorb(s,e)==0 && ...) continue;`.
   One write spends the sector's `CACHE_WRITE_ATTEMPTS` (3) and gives it up
   (`fault_loss`, which restarts `attempts` at 0 for the next failing sector).
4. FreeCOM's `TYPE CON >> E:\F00000.TXT` writes each line and then `"\r\n"`
   separately (`third_party/freedos/freecom-master/cmd/type.c` 73-74, then a
   final write at 78). The second write dirties the same sector again: three
   more attempts, a second loss, `faults=6 lost=2`.
5. The serial record comes from the storage writer's pass (`mount.c`
   3476-3497), which prints only when the counters changed since its previous
   pass. Both writes finished between two passes: one merged record.

The suite's `recorded` step (a lazy-writer record after the first failed
attempt) and the `lost=1` record assume write-behind, which a USB stick does
not use by default. Which side changes is a lead decision (below).

### Silent loss on write-through (fixed)

On a write-through volume `transaction_durable` absorbs the recorded loss so
the write succeeds (`fat.c` 4154; its comment: "the loss is reported to its
owners at close"). But `vfs_description_changed_locked` counted the durable
change as settled (`vfs.c` 4014,
`now=state.accepted>state.durable ? state.accepted : 0`), so the owner's
close returned 0. The loss was reported to nobody (contrary to rules 6 and 7).
Host reproductions on `f718ffe07` sources: `test_vcache` "the owner's close
returned 0 after two lost write-through writes"; unified IFS 1106h close
`ax=4358 cf=0 raise=0`. The case's `close-fault` step would have failed too.

Change:

- `fat.h`/`fat.c`: the source volume counts the durable publications that
  absorbed a recorded loss (`fault_absorbed`).
- `vfs.c`: the turn owner's snapshot `fault_seen` is taken at the outermost
  writer-turn take. Turn suspensions keep it (`turn_seen_save` and
  `turn_seen_restore` in the transaction guard and `wait_unturned`), because
  the durability wait runs without the turn (`fat.c`
  `transaction_publish_images`).
- `vfs_description_changed_locked` charges a difference to the description
  being changed: `lazy_version=accepted`, `lazy_first=fault_high`. At close,
  `lazy_lost` then reports the write fault once: DOS error 29, INT 24h AH=09h,
  DI=0Ah. Descriptions that changed nothing are not charged. A writer whose
  change ran while the owner's turn was suspended can also be charged
  (over-report; other paths in rule 6); the owner itself is never missed,
  because the count is read and consumed before any namespace drop (review
  F1, below).

### `disk=4294967295`

`storage_volume.disk` indexes the fixed-disk table `s->raw[]` (`STORAGE_DISKS`
16, `mount.c` 482 and 628), used by DISK_GET_INFO and disk leases. USB,
PCMCIA and floppy volumes are not in that table: `mount.c` 709, 766, 1171
(USB `add_removable`) and 1322 set `disk=UINT32_MAX`, and the record prints it
with `%u`. It is the "no fixed disk" sentinel. Not changed.

### Producer retries on write-behind volumes (not changed)

On a write-behind volume (fixed disks by default), once the lazy writer's first
fault leaves `barrier_pending` set (`faults=1 lost=0`, retrying), a producer's
reservation returns `-FS_EAGAIN` (`cache.c` 1738). Its EAGAIN branch then runs
the pending barrier as explicit (`cache.c` 1798) and spends the remaining
attempts at once, before the dirty-age backoff. Host probe: a `mkdir`, or
writes past twice the dirty budget, reached `faults=3 lost=1` with the clock
frozen. Left for the lead (latency and liveness of producers).

### Decisions (lead, 2026-12-25)

- D1: (a). The default stick is write-through (Windows 98 Resource Kit ch. 26
  and ch. 10; `win98-class-resource-management.md`), and the kernel follows
  that model. The suite's `recorded` step asserted an intermediate
  write-behind record that this model never produces; it is merged into the
  `lost` step, which waits (from the `append` step's first line) for one
  record with `faults=[1-9]\d* lost=[1-9]\d* hard_error=recorded
  scope=sector fallback=lost resident=0`. The hard-error, abandonment and
  residency checks stay; the close-fault step and the `one-close-fault`
  assertion are unchanged. Rule 7 of `fat-metadata-write-behind.md` now says
  that the record carries the counts cumulated since the writer's last pass.
- D2: not changed for 1.0.0-beta.1. Producers that run a pending barrier
  after the lazy writer's first fault (cache.c 1738/1798) stay as they are;
  the change touches producer liveness under the vfs lock and needs its own
  directive and QEMU evidence.
- D3: the `UINT32_MAX` sentinel stays and is documented in rule 7.

### Review rv-dosclose4 (REWORK, fixed by the lead)

- F1 (Medium): `vfs_description_changed_locked` read and consumed the
  absorbed count after `lazy_state`, whose VFS_IO drops the namespace lock.
  A caller that already gave up the turn (native ftruncate, Win32
  SetEndOfFile/SetFileTime/CreateFile attributes) could meet another
  writer's fresh take there (snapshot resynced: silent loss) or a resumed
  owner's restore (the wrong description charged, the owner missed). The read
  and the consumption now happen before `lazy_state`. New host test
  `fault_write_through_turnless` (FAT16, FAT32): a turn-less
  `FAT_TX_WRITE`, with and without another writer taking drive C's turn
  inside lazy_state's VFS_IO (host-only hook `vfs_host_completion_window`,
  `FS_HOST`). With the read after `lazy_state` the window variant fails
  (owner close 0, `test_vcache.c:563`); with the fix both pass
  (`fx-dosclose4 checks=72`).
- F2 (model): the write returns success on a write-through stick and the loss
  is reported at close, while Windows 98 reports it on the write request.
  Description-less metadata calls (rename, delete, mkdir, attributes or
  times by path) also return success, and their loss is reported only by the
  volume record (re-review L1). Pre-existing since round 2; recorded as a
  deviation in rule 6 and listed for the owner; a later directive decides
  whether a recorded loss goes back to the call itself.
- F3 (Low): further over-report paths (write-behind reclaim checkpoints,
  `FAT_TX_LOG_WRITE`) recorded in rule 6.
- F4 (Low): rule 7 now says an intermediate `fallback=retry` record appears
  only when a writer pass runs between attempts.
- F5 (Low): the absorption (rule 5) and the charge (rule 6) are in the design
  document.

### Host evidence (fx-dosclose4)

"Before" = the same test sources compiled against `f718ffe07`
`src/kernel/{fs,vm,core,include}` and `src/shared` exported with `git archive`.

| Test | Before (`f718ffe07`) | After |
| --- | --- | --- |
| `test_vcache` `fault_write_through` (FAT16/32): write-through removable volume, 104-byte file, armed data sector, writes of 23, 2 and 0 bytes | FAIL: owner's close returned 0 (silent loss) | PASS: faults 3/1 after the first write, 6/2 after the second, clock unchanged, writer pass writes nothing, disk keeps the old bytes, owner's close -5 once, unrelated close 0, delete/rename/new file succeed, next start ScanDisk thorough |
| same, another writer takes and drops drive C's turn during each durability wait (from the volume's publication observer) | n/a (first variant already fails) | PASS (4 intrusions); with `turn_seen_restore` disabled: FAIL, silent loss |
| `dos_file_api_test --dosclose-ifs-write-through` (unified IFS 1109h writes, 1106h close) | FAIL: `ax=4358 cf=0 raise=0` | PASS: error 29, INT 24h AH=09h DI=0Ah, slot and SFT released, no Retry armed; unrelated close silent; 1113h delete, rename, new file succeed |

Regression runs on the final sources, all exit 0:

- `tests/host/dos/run_file_api.sh`: 9 of 9 groups.
- `scripts/test/host_fs_tests.sh` groups `--vcache`, `--storage` (STORAGE
  checks=4732), `--publication`, `--ordered-write`, `--description-slots`,
  `--cache-reservation`, `--writer-wake` and `--fat12`.
- `test_writeback`, `test_fairness`.
- `test_kernel32.py` `test_shell_save_final_close_publication_error` (Win32
  close path).
- Kernel-flag compiles of `vfs.c` and `fat.c`, with no symbol delta from the
  base.
- `native_layout_inventory.py --check-classes`.

QEMU was not run.

### Re-review rv-dosclose4b (SHIP)

F1 verified caller by caller; the host-only hook is absent from the kernel
object; the turn-less test fails without the fix. Documentation precision
(L1: description-less metadata losses; N1: sections never reaches the window;
N2: rule 5 wording) fixed at merge. Follow-ups outside this item: a
caller-level write-through fault test for native ftruncate or Win32
SetFileTime (N3), and P1: `sections.c` grows a FAT file through
`file_truncate_locked` under `vfs_lock(vfs,0)` without a drive reservation,
so `vfs_fat_transaction_locked` refuses it with `-FS_EIO` (CreateFileMapping
larger than its file; by code reading, not yet reproduced).
