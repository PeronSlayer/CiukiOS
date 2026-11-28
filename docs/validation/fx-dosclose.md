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
