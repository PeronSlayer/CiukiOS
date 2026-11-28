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
