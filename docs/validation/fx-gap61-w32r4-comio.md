# fx-gap61 w32r4 comio: overlapped COM ReadFile/WriteFile and COMMTIMEOUTS

Written 2026-11-20 (lane w32r4, part comio), host evidence only: no QEMU, image build or hardware run.
Row: W32-2 (KERNEL32 personality). Follows `docs/validation/fx-gap61-w32r3-kmisc.md` section 5, where
ReadFile/WriteFile with an OVERLAPPED on a COM handle opened with FILE_FLAG_OVERLAPPED kept the synchronous
file-service contract and SetCommTimeouts refused interval and multiplier timeouts (ERROR_NOT_SUPPORTED).

## 1. Sources

- Microsoft Learn: [ReadFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile),
  [WriteFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-writefile),
  [ReadFileEx](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfileex) ("communications
  resource" handles opened with FILE_FLAG_OVERLAPPED; "ignores the OVERLAPPED structure's hEvent member"),
  [GetOverlappedResult](https://learn.microsoft.com/en-us/windows/win32/api/ioapiset/nf-ioapiset-getoverlappedresult),
  [COMMTIMEOUTS](https://learn.microsoft.com/en-us/windows/win32/api/winbase/ns-winbase-commtimeouts) (interval
  "before the arrival of the next byte", total = multiplier x bytes + constant, zero = not used, MAXDWORD/0/0
  "return immediately with the bytes that have already been received", and the remark for
  MAXDWORD/MAXDWORD/constant: bytes there - return at once; none - "waits until a byte arrives and then returns
  immediately"; none within the constant - times out),
  [PurgeComm](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-purgecomm) (PURGE_RXABORT/
  PURGE_TXABORT "terminates all outstanding overlapped read/write operations"),
  [WaitCommEvent](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-waitcommevent),
  [Time-Outs](https://learn.microsoft.com/en-us/windows/win32/devio/time-outs).
- Allen Denver, "Serial Communications", Microsoft Windows Developer Support, 11 December 1995
  ([Microsoft Learn archive](https://learn.microsoft.com/en-us/previous-versions/ff802693(v=msdn.10))): overlapped
  operations "may or may not be completed immediately"; a time-out completes the operation and "There is no error
  code that is returned by ReadFile, WriteFile, GetOverlappedResult, or WaitForSingleObject ... GetOverlappedResult
  returns TRUE, but dwBytesTransferred contains the number of bytes that were transferred before the time-out";
  all-zero timeouts: "an overlapped operation will not finish until all the characters are transferred or the
  operation is aborted"; a port open for overlapped operations "allows multiple threads to do I/O operations at the
  same time"; "ReadFileEx ... is not available on Windows 95".
- Platform SDK, January 1999 (MSDN mirror): [ReadFileEx](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/filesio_0660.htm)
  - the only platform note on COM ports is labelled "Windows 95:" ("neither ReadFileEx nor WriteFileEx can be used
  by the comm ports to communicate"); [ReadFile](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/filesio_39id.htm)
  ("Windows 95: For asynchronous read operations, hFile can be a communications resource, mailslot, or named pipe
  handle opened with the FILE_FLAG_OVERLAPPED flag"; "If hFile was not opened with FILE_FLAG_OVERLAPPED ...
  ReadFile does not return until the read operation has been completed");
  [CancelIo](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/filesio_06gf.htm) ("Requires Windows 98
  or later"; operations "issued by the calling thread"; a handle not opened with FILE_FLAG_OVERLAPPED "does
  nothing"); [GetOverlappedResult](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/synchro_75v8.htm)
  ("Windows 95 and Windows 98: If bWait is TRUE, the hEvent member of the OVERLAPPED structure must not be NULL";
  the file-handle signalling is "Windows NT:").
- Microsoft KB Q125717, "Limitations of Overlapped I/O in Windows 95"
  ([MSDN mirror](https://techshelps.github.io/MSDN/KB/Source/win32sdk/q125717.htm)): no overlapped I/O on files,
  disks, pipes or mailslots (ERROR_INVALID_PARAMETER), overlapped I/O on serial and parallel ports fully supported.
- Wine 10.0 (`build/external/wine-10.0`, read only): `dlls/ntdll/unix/file.c` `get_io_timeouts`,
  `get_next_io_timeout`, `get_io_avail_mode`, `NtReadFile`/`NtWriteFile` serial paths and `async_read_proc`/
  `async_write_proc` (a timeout with bytes moved is STATUS_SUCCESS); `server/serial.c` `serial_queue_async` (total
  timeout = constant + multiplier x count) and `serial_reselect_async` (interval timer armed once input is there);
  `dlls/kernelbase/file.c` `GetOverlappedResultEx` (Internal STATUS_PENDING -> ERROR_IO_INCOMPLETE without wait).
  Microsoft serial.sys behaviour quoted in Wine/MS docs: one pending IOCTL_SERIAL_WAIT_ON_MASK per handle (a second
  one fails with STATUS_INVALID_PARAMETER), timeouts computed when the request starts.

Windows 9x and NT differ here in two documented points, both handled: Windows 9x requires hEvent for
GetOverlappedResult(bWait TRUE) (CiukiOS accepts NULL and waits on the operation's status, which gives the NT result);
Windows 95 refuses ReadFileEx/WriteFileEx on COM ports, Windows 98 (no restriction in the January 1999 SDK) and NT
accept them, so CiukiOS accepts them.

## 2. Design

The COMMTIMEOUTS clock and the request queue are in KERNEL32 (`sdk/win32/kernel32/comm.c`), the data movement in
the driver as bounded steps.

- Driver (`src/kernel/drivers/com.c` `com_transfer_step`, `src/kernel/drivers/com_native.c` `com_transfer_user`):
  devctl `COM_TRANSFER` 0x434f010e, record `ciuki_com_transfer` (40 bytes: version, size, flags, buffer, bytes,
  timeout_ms, abort, cancel, result, reserved), reachable through the Win32 file service (`W32_F_COMM`) with
  GENERIC_READ or GENERIC_WRITE by direction. One step moves at most CIUKI_COM_QUEUE (1024) bytes; when nothing can
  move it waits at most timeout_ms (<= 60000) for input/output room. With CIUKI_COM_TRANSFER_EPOCHS a PurgeComm
  abort of the direction since `abort` fails the step (-EINTR -> ERROR_OPERATION_ABORTED) and a `COM_CANCEL` since
  `cancel` ends it (-ECANCELED -> ERROR_CANCELLED 1223), in both cases before any byte moved; the current epochs
  are always returned. The user buffer is pinned before a byte leaves the receive queue. Devctl `COM_CANCEL`
  0x434f010f (`ciuki_com_purge`, flags 0) bumps the lease's cancel epoch and wakes every `COM_TRANSFER` and
  `COM_WAIT_EVENT` wait once (`com_wait_event` returns -ECANCELED). Both devctls are classified in
  `tests/host/security/policy_census.py`; the native devctl path does not route them (-ENOTTY).
- KERNEL32 (`comm.c`): every COM port opened by name through CreateFile (`COMn`, `\\.\COMn`, confirmed by
  COM_GET_STATUS) is tracked with its FILE_FLAG_OVERLAPPED flag (round 3 tracked only overlapped opens).
  ReadFile/WriteFile (`files.c` hook `k32_comm_io`), ReadFileEx/WriteFileEx (`apc.c` hook `k32_comm_io_ex`),
  WaitCommEvent, CancelIo/CancelIoEx (`npipe.c` hook `k32_comm_cancel`) and CloseHandle (`k32_comm_forget`) are
  operations of that table.
  - Timing (Wine `get_io_timeouts`/`get_next_io_timeout`): read total = constant + multiplier x bytes (multiplier
    MAXDWORD adds nothing), interval counted from the last byte once one arrived, MAXDWORD/0/0 polls once,
    MAXDWORD/MAXDWORD/constant completes on the first byte (Microsoft Learn remark; Wine 10.0 instead waits the
    constant for the whole buffer: deviation from Wine, documented behaviour kept); write total = constant +
    multiplier x bytes; all zero = no timeout. The clock starts when the request starts (the first of its
    direction at issue, a queued one when its turn comes, as serial.sys computes timeouts in its start routine).
    A timeout completes the call successfully with the bytes so far (Denver), also with zero bytes.
  - Issue: the first read (write) of its direction moves what it can at once (timeout 0); a later one only takes
    the epochs. If the request is satisfied, or MAXDWORD/0/0, or the first byte in MAXDWORD/MAXDWORD/constant,
    ReadFile returns TRUE with the count, Internal 0, InternalHigh = count and the event set. Otherwise, on a handle
    opened with FILE_FLAG_OVERLAPPED and with an OVERLAPPED: Internal = STATUS_PENDING, the event is reset at the
    start, FALSE/ERROR_IO_PENDING; a worker thread of the handle and direction completes requests in issue order
    (Internal 0 or 0xC007xxxx with the Win32 error, InternalHigh = bytes moved, then SetEvent; ReadFileEx/WriteFileEx:
    the completion routine is queued to the issuing thread with QueueUserAPC on a duplicated thread handle, also
    when the call completed at once, hEvent untouched). Without the flag (or without an OVERLAPPED) the same steps
    run in the calling thread and the call blocks; the OVERLAPPED is not touched.
  - GetOverlappedResult (`npipe.c` `k32_overlapped_result`, unchanged): STATUS_PENDING and bWait FALSE ->
    ERROR_IO_INCOMPLETE; bWait TRUE waits on hEvent, or polls Internal each millisecond with hEvent NULL.
  - Aborts: PurgeComm(PURGE_RXABORT/PURGE_TXABORT) fails every read/write issued before it (in progress or still
    queued: they carry the issue epoch) with ERROR_OPERATION_ABORTED and the bytes moved so far in InternalHigh;
    later requests are not affected; WaitCommEvent is not affected. CancelIo marks the calling thread's
    asynchronous operations, CancelIoEx(h, ov) one or all, then COM_CANCEL wakes the driver waits; an operation
    woken by a cancel meant for others continues with the new epoch. CloseHandle marks every operation of the handle
    (synchronous ones of other threads too: serial.sys ends all requests at cleanup), wakes them, and waits until
    they ended and the workers left before the kernel handle closes, so no step can reach a later handle with the
    same value. ERROR_CANCELLED never reaches the application.
  - WaitCommEvent on a tracked handle is the same kind of operation (one per handle, a second fails with
    ERROR_INVALID_PARAMETER as in serial.sys); the round-3 asynchronous wait and its one-second slices are kept.
  - SetCommTimeouts accepts every combination except MAXDWORD/MAXDWORD/MAXDWORD (ERROR_INVALID_PARAMETER, serial.sys),
    stores it in the handle (GetCommTimeouts returns it) and sets the driver's line timeouts to the nearest bounded
    value for handles KERNEL32 does not track (a port with queued bytes keeps the old line values instead of failing
    the call, which round 3 did with ERROR_BUSY).
- Kernel W32 file service (`src/kernel/proc/win32/files.c`, COM branch of `W32_F_COMM` only): routes
  `COM_TRANSFER` to `com_transfer_user` with the thread-termination cancellation rule, maps -ECANCELED to 1223 for
  COM_TRANSFER and COM_WAIT_EVENT, returns the event epoch also on a cancelled wait.

## 3. Bounds

| Resource | Bound | Beyond |
| --- | --- | --- |
| Tracked COM handles per process | 64 (`K32_COMM_OVL_MAX`) | untracked: synchronous file service, blocking waits |
| Outstanding operations per handle (reads, writes, one WaitCommEvent, blocking calls) | 16 (`K32_COMM_OPS_MAX`) | ERROR_NOT_ENOUGH_MEMORY |
| Worker threads per handle | 3 (reads, writes, WaitCommEvent) | - |
| One driver step | 1024 bytes, 1000 ms of waiting (`K32_COMM_SLICE_MS`), kernel cap 60000 ms | next step |
| CloseHandle wait for aborted operations | 3000 ms (`K32_COMM_CLOSE_WAIT_MS`); in practice the COM_CANCEL wake ends them at once | the slot stays reserved until they end |

No data is lost: the driver reports an abort or cancel only for a step that moved nothing; a read pins the user
buffer before taking bytes from the queue; an aborted request reports its partial count in InternalHigh; when no
worker thread can be created, a request that already moved bytes at issue completes successfully with them, and
requests queued behind it (which moved nothing) fail with ERROR_NOT_ENOUGH_MEMORY instead of waiting forever.

## 4. Before and after

Before (round-3 sources `git show HEAD:sdk/win32/kernel32/{comm,files,npipe}.c` linked into the new test, scratch
build): `FAIL line 295: SetCommTimeouts(h, t) (error 50)` (no timeouts refused with ERROR_NOT_SUPPORTED); with that
check tolerated, `FAIL line 298: !ok && GetLastError() == 997 && ov->internal == 0x103` (ReadFile on an overlapped
COM handle completed synchronously with 0 bytes, never ERROR_IO_PENDING). The driver test does not compile on HEAD
(no `com_transfer_step`, `COM_TRANSFER`, `COM_CANCEL`).

After: see section 5.

## 5. Tests

- `python3 -m unittest tests.host.win32.test_comm_io` (`tests/host/win32/kernel32_comm_io_test.c`, production
  comm.c, files.c, npipe.c, text.c, wide.c; -m32, ASan/UBSan/LSan, real threads; model of the COM lease following the
  COM_TRANSFER/COM_CANCEL contract): overlapped read pending until all bytes (no timeouts), ERROR_IO_INCOMPLETE with
  bWait FALSE, event reset at start and set at completion, immediate completion, MAXDWORD/0/0 with and without data,
  interval timeout (from the last byte, not before the first), total timeout (TRUE with 0 bytes after >= 65 ms for
  10 x 4 + 30), MAXDWORD/MAXDWORD/constant (first byte, and empty expiry), NULL hEvent, zero-byte read; overlapped write
  immediate, pending until room, WriteTotalTimeout partial success, access denied (5); PURGE_RXABORT ending an
  in-progress and a queued read (995, partial count 3), later reads unaffected and served in issue order,
  PURGE_TXABORT ending a write and not a read, CancelIo from another thread cancelling nothing and from the issuing
  thread cancelling (995), read + write + WaitCommEvent outstanding together (three workers), a second WaitCommEvent
  refused (87), CloseHandle with a pending read and WaitCommEvent (both 995, no driver step after the close, port
  reopens); ReadFileEx/WriteFileEx routine queued to the issuing thread (pending and immediate, hEvent untouched,
  thread handles closed); 16 outstanding reads then ERROR_NOT_ENOUGH_MEMORY, one worker, completions in order,
  CloseHandle aborts the rest; no worker thread: bytes moved at issue reported, queued requests fail with 8;
  non-overlapped handle blocks with an OVERLAPPED (untouched, no worker) and honours the interval and total timeouts.
  Repeated 30 times sequentially and 24 times four in parallel: no failure.
- `python3 -m unittest tests.host.test_com` (`tests/host/com_test.c`, production com.c and com_native.c over the
  UART model): COM_TRANSFER validation, poll with epochs, wait ended by an arriving byte, expiry, thread
  cancellation, COM_CANCEL during the wait and a stale cancel epoch (nothing moved, bytes stay queued), PURGE_RXABORT
  before and during the wait, write abort leaves reads alone, writes bounded by the output queue and the
  WriteTotalTimeout expiry, COM_CANCEL ending a WaitCommEvent wait; `com_transfer_user` pins before moving (a
  faulting buffer leaves the 3 received bytes queued), read/write through the user boundary, access mode, size limit.
- `python3 -m unittest tests.host.win32.test_hlutils` (round-2/3 `hlutils/comm_test.c` kept passing; an open without
  FILE_FLAG_OVERLAPPED is now tracked and still waits synchronously; SetCommTimeouts line mapping unchanged).
- ABI: `tests/host/abi_layout_test.c` rows for `ciuki_com_transfer` (one field per line) and the four constants;
  `bash scripts/test/host_kernel_tests.sh --abi`; `scripts/gen_api_reference.py` regenerated `docs/developer-api.md`.
- Compile checks: `build/codex/w32r4/kcc.py` (kernel flags) on com.c, com_native.c, proc/win32/files.c;
  `build/codex/w32r4/pecc.py` (PE flags, 4 KiB frame limit, -Werror) on comm.c, files.c, apc.c, npipe.c.

## 6. Remaining and deviations

- With hEvent NULL the file handle object is not reset/signalled (NT behaviour; Windows 9x requires hEvent for a
  waiting GetOverlappedResult): WaitForSingleObject(hFile) stays signalled, GetOverlappedResult waits on Internal.
- A COM handle duplicated or inherited is not tracked: synchronous file service with the driver's bounded line
  timeouts, as in round 3.
- Write completion means "accepted into the driver's 1024-byte output queue" (Windows 9x VCOMM queue model), not
  "sent on the wire"; EV_TXEMPTY reports the drained queue.
- No QEMU or hardware evidence yet (real 16550 on the trial machine): see the lane report for the records to look for.
