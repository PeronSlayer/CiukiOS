# fx-gtatexconv: GTA III's first-run texture conversion on the T23

Validation record for `docs/directives/fx-gtatexconv.md` (base `be06ecaf1`),
written 2026-12-20. Host evidence only. No QEMU was run, no image was built,
and nothing ran on the trial machine. No game file was used: every replay
uses seeded bytes or synthetic textures.

## 1. The trial (directive facts, upd14j, boot 197)

- gta3.exe reached the loading screen "Conversione texture per prestazioni
  ottimali con la tua scheda video" (the CVT_MSG text) on a D3D8 lease
  (`path=mesa`). The progress bar stopped partway.
- `MODELS\TXD.IMG` was absent: the open returned error 2, so the game
  started its first-run conversion.
- From 02:09 to at least 02:17, one CdStream-like thread read `gta3.img`
  (170,891,264 bytes) without a break. Each 4 s window had about 880 reads
  and about 210 MB, with `requested == bytes`, `errors=0` and `seeks=0`
  (OVERLAPPED offsets).
- WriteFile was called 0 times.
- The process used about 16 % CPU. The main thread spent about 705 ms/s in
  waits. The reader spent about 460 ms/s in ReadFile, every read served from
  the cache.

## 2. Sources

- re3, the open reverse-engineered GTA III source. It was read for
  behaviour only and no code was copied. The upstream repository
  (halpz/re3) is DMCA-disabled, so the files were read from the mirror
  https://github.com/burt111/re3:
  - `src/rw/TexRead.cpp`: `CreateTxdImageForVideoCard`,
    `CheckVideoCardCaps`, `WriteVideoCardCapsFile`.
  - `src/core/main.cpp`: `ConvertingTexturesScreen`,
    `DealWithTxdWriteError`.
  - `src/core/Streaming.cpp`: `CStreaming::Init`,
    `ConvertBufferToObject`, `ProcessLoadingChannel`, `FlushChannels`,
    `LoadAllRequestedModels`.
  - `src/core/CdStream.cpp` and `src/core/config.h` (`TXDSTORESIZE = 850`).
- librw, an MIT reimplementation of the RenderWare D3D8 driver:
  https://github.com/aap/librw, `src/d3d/d3d8.cpp` (`readNativeTexture`,
  `writeNativeTexture`) and `src/d3d/d3d.cpp` (raster creation:
  `CreateTexture(..., D3DPOOL_MANAGED)`, `LockRect` per level, the format
  map).
- `DATA\CAPS.DAT`: https://www.grandtheftwiki.com/CAPS.DAT
- Microsoft documentation:
  - ReadFile:
    https://learn.microsoft.com/windows/win32/api/fileapi/nf-fileapi-readfile
  - GetOverlappedResult:
    https://learn.microsoft.com/en-us/windows/win32/api/ioapiset/nf-ioapiset-getoverlappedresult
  - IDirectInputDevice8::Acquire:
    https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417818(v=vs.85)
  - DirectInput return values:
    https://learn.microsoft.com/es-es/previous-versions/windows/desktop/ee416869(v=vs.85)
  - IDirectInputDevice8::SetCooperativeLevel:
    https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417921(v=vs.85)
- Raymond Chen, The Old New Thing:
  - Synchronous overlapped reads at end of file:
    https://devblogs.microsoft.com/oldnewthing/20150121-00/?p=44863
  - Waiting on a file handle (hEvent NULL):
    https://devblogs.microsoft.com/oldnewthing/20121012-00/?p=6343

## 3. What the game does (behaviour)

**Decision.** `CStreaming::Init` opens `MODELS\TXD.IMG` for reading.
- If the file exists and `CheckVideoCardCaps()` matches `DATA\CAPS.DAT`,
  TXD.IMG is added as the second CD image.
- Otherwise the game runs `Init2()`, then `CreateTxdImageForVideoCard()`.
  On success it shuts streaming down, adds TXD.IMG and runs `Init2()`
  again.
- `CheckVideoCardCaps` compares four RenderWare raster-format answers
  (`_rwD3D8FindCorrectRasterFormat` for 8888, 888, 1555 and PAL8|8888)
  with CAPS.DAT.

**The conversion** (`CreateTxdImageForVideoCard`) runs these steps in order:
1. `FlushRequestList`.
2. `RwStreamOpen(rwSTREAMFILENAME, rwSTREAMWRITE, "models\\txd.img")`.
   This is the C runtime's `fopen(..., "wb")`, that is
   `CreateFile(GENERIC_WRITE, ..., CREATE_ALWAYS)`.
   - **TXD.IMG is created here, before the first progress frame.**
   - If the open fails, Windows NT/2000/XP loops in
     `DealWithTxdWriteError(0, 850, "CVT_CRT")` (bar at 0, the CVT_CRT
     text). Windows 9x returns false and keeps using gta3.img.
3. For each of the 850 TXD slots:
   - Draw one progress frame (`ConvertingTexturesScreen(i, 850, "CVT_MSG")`:
     the splash, the bar at i/850, the text, then
     `DoRWStuffStartOfFrame`/`EndOfFrame`). If the camera update fails, the
     frame is skipped and the loop continues.
   - If the slot is in the image: `RequestTxd(i, KEEP_IN_MEMORY)`,
     `RequestModelStream(0)` and `FlushChannels()`. That is one CdStream
     request, `CdStreamSync`, then `ProcessLoadingChannel` →
     `ConvertBufferToObject` → `CTxdStore::LoadTxd` (or `StartLoadTxd`
     above 200 sectors) → `RwTexDictionaryGtaStreamRead`. Each native
     texture becomes a managed `CreateTexture` plus a `LockRect` write per
     level.
   - If the dictionary loaded: `RwTexDictionaryStreamWrite` to TXD.IMG (a
     read-only `LockRect` per level), padding to 2048 bytes, a directory
     entry, then `RemoveTxd(i)`. A write failure loops in
     `DealWithTxdWriteError(i, 850, "CVT_ERR")`. That loop draws frames and
     polls the pad, and reads nothing.
   - `FlushRequestList`.
4. After the loop: `RwStreamClose`, `WriteDirFile("models\\txd.dir")`, then
   `WriteVideoCardCapsFile` (CAPS.DAT, 16 bytes).

**Completion condition.** The conversion completes when all 850 slots have
been visited. A slot whose dictionary fails to load is skipped (its
`texDict` is nil) and the loop still advances and draws the next frame. The
loop itself makes one request per slot. It cannot re-read the same block
indefinitely.

**The streamer** (`CdStream.cpp`):
- `CdStreamInit` calls `GetDiskFreeSpace`, then adds `FILE_FLAG_NO_BUFFERING`
  when sectors are ≤ 2048 bytes, and `FILE_FLAG_OVERLAPPED`.
- It makes a one-sector probe read at offset 0 on a first handle. If
  ReadFile returns TRUE or `ERROR_IO_PENDING`, async mode is chosen. The
  first handle is then closed.
- The image is reopened with `GENERIC_READ`, `FILE_SHARE_READ`,
  `OPEN_EXISTING` and
  `NO_BUFFERING|OVERLAPPED|RANDOM_ACCESS|READONLY`.
- A reader thread, one priority below the main thread, waits on the
  "CdStream" semaphore. It then calls `ReadFile(h, buf, n*2048, NULL, &ov)`
  with `ov.Offset = sector*2048` and `hEvent = NULL`. It calls
  `GetOverlappedResult(TRUE)` only after `ERROR_IO_PENDING`. Finally it
  releases the channel's semaphore when the main thread waits in
  `CdStreamSync`.

**Loops that re-read one block.** Only `LoadAllRequestedModels` (called by
`CGame::Initialise` after `CStreaming::Init`, and by level loads) repeats a
read without drawing frames:
- The inner `do status = CdStreamRead(...); while (CdStreamSync(0) ||
  status == STREAM_NONE)` repeats only on a read error. The trial had
  errors=0, so this is excluded.
- The outer `while` repeats forever when `ConvertBufferToObject` keeps
  failing, because the failed file is re-requested (`ReRequestModel`).
  This happens for a dictionary that fails to load (a failed raster
  creation, lock or allocation), and for a model whose dictionary is not
  in memory.

**The trial's numbers.**
- About 210 MB per 4 s is the whole 170.9 MB archive every 3.3 s. A
  progressing conversion visits each of the 850 slots once.
- The process's user time was about 50 ms/s for about 220 reads/s, about
  0.23 ms per 240 KB read. That is far too little to create and fill a
  dictionary's textures from 240 KB of texels on a Pentium III.
- So the trial matches one request read again and rejected early (the
  outer loop above, or an equivalent retry), not a slow conversion. The
  bar stood still because no frame is drawn while that loop runs.

**"TXD.IMG never created".** With the order above, the file is created
before the first CVT_MSG frame, and the screen showed CVT_MSG with the bar
partway.
- The kernel's file records report failed opens, not successful ones, so
  the log does not establish that TXD.IMG was never created.
- An empty TXD.IMG may exist on the disk, or its directory entry was lost
  at power-off.
- WriteFile=0 does establish that no dictionary was written and that
  CAPS.DAT was not written. The conversion never finished.

## 4. CiukiOS layers checked against Windows XP

### 4.1 kernel32 ReadFile at an OVERLAPPED offset, GetOverlappedResult, NO_BUFFERING

**kernel32.** `sdk/win32/kernel32/files.c` `io()` sends `W32_F_READ` with
flag `0x10000` and the OVERLAPPED offset. The call completes synchronously.
On success it sets `Internal=0` and `InternalHigh=bytes`, signals `hEvent`
if one is given, and returns TRUE.
- Windows also returns TRUE when an overlapped read completes synchronously
  (a cached read), and GTA III treats TRUE as success.
- `GetOverlappedResult` is never reached on this path: the game calls it
  only after `ERROR_IO_PENDING`.

**Kernel.** `src/kernel/proc/win32/files.c` reads at the given offset
(`file_io_locked`, positioned) and leaves the handle's pointer alone.

**Host replay.** `tests/host/fs/gtaimg.py` (`gtaimg_paths.c`) runs the
production Win32/VFS/FAT/cache path on a fake disk:
- GTA III's open flags and the probe handle.
- 1,500 random requests of 1–128 sectors forward and backward.
- The same 117-sector block 400 times, then its neighbours.
- Half-cluster starts.
- Reads larger than one relay chunk.
- The CRT's TXD.IMG writer (`CREATE_ALWAYS`, 4096-byte writes, ftell)
  interleaved, then read back.

It ran on 4 KiB clusters with a 32 MiB and an 8 MiB cache, and on 512-byte
clusters. Result: every byte matches its offset (each 512-byte block of the
seeded archive carries its own offset), the pointer stays unmoved, and
fsck is clean. The file layer returns what Windows returns for GTA III's
calls.

**Deviations found (not GTA III's cause; lead decisions, §7).**
- *Synchronous handle with an OVERLAPPED offset.* Microsoft's ReadFile page
  says the system updates the OVERLAPPED offset and the file pointer
  before ReadFile returns. CiukiOS does not move the pointer for any
  positioned read: the kernel does not record `FILE_FLAG_OVERLAPPED` at
  open. GTA III's handle is overlapped, which has no pointer semantics.
- *End of file.* The ReadFile page says that with an OVERLAPPED structure
  a read at end of file returns FALSE with `ERROR_HANDLE_EOF` (38).
  Measured on CiukiOS (a temporary probe in the replay, not committed): a
  positioned read at the end returns success with 0 bytes. A read crossing
  the end returns the short count, as Windows does. GTA III's requests
  lie inside the archive.

### 4.2 Direct3D 8 (WineD3D 9.0) on the Savage Mesa driver

`tests/host/win32/d3d9` `--rwconv` (`rwconv.c`, `test_rwconv.py`) runs the
complete upstream COM → WineD3D → production WGL/Mesa 7.11.2 SuperSavage →
kernel DRM verifier path, at the T23's 640x480 16-bit mode.

**Format questions.** `CheckDeviceFormat(R5G6B5, 0, TEXTURE)` returns
D3D_OK for A8R8G8B8, X8R8G8B8, A1R5G5B5, R5G6B5, A4R4G4B4, X1R5G5B5, DXT1
and DXT3, and `D3DERR_NOTAVAILABLE` for P8. These are the T23's boot 193
answers.

**Device.** The game's own: HAL, `HARDWARE_VERTEXPROCESSING|PUREDEVICE`,
640x480 R5G6B5 full screen, one back buffer, `FLIP`, D16.

**Conversion.** 160 dictionaries of 24 managed textures (3,840 textures,
11,520 levels):
- Every accepted format.
- Square and oblong power-of-two sizes from 8 to 512.
- Single levels and full mip chains.
- Each level written through `LockRect(0)` and read back exact through
  `LockRect(D3DLOCK_READONLY)`, then released, with one progress frame
  (Clear, BeginScene, textured splash quad, bar rectangles, EndScene,
  Present) per dictionary.
- `--rwconv-draw` also draws every texture once.

**Result.** All calls succeed. Readback is byte-exact, there are no GL
errors and no verifier rejections, and 161 (or 321) presents were made.
The process heap stays within 45 KB of its level after the second
dictionary (the run with every texture drawn; the test allows 256 KB), and
`GetAvailableTextureMem` is unchanged. No CiukiOS
Direct3D defect shows in the conversion's sequence.

**Limits.**
- The DRM verifier checks packets, not the T23's card memory or rasterized
  pixels.
- RenderWare's real D3D8 driver may order its calls differently from
  librw.
- Textures above 512 were not exercised.

### 4.3 TXD.IMG creation

The replay creates `C:\PROGRAMS\GTAIII\MODELS\TXD.IMG` with the C runtime's
`CREATE_ALWAYS` call and writes and reads it back while the archive reads
run. On the trial, CVT_MSG on screen shows that the game's open succeeded:
a failure would show CVT_CRT at 0 on an NT-reporting system, or skip the
conversion on a 9x-reporting one.

### 4.4 Menu and cursor (directive item 3)

Boot 197 never reached the menu, so there is no new menu evidence. fx-gtamenu
covers boot 193's white menu.
- *Sprites.* The converted textures draw in every format the conversion
  can produce without GL errors (`--rwconv-draw`).
- *Cursor.* The first `Acquire` answer, `0x80070005`, is
  `DIERR_OTHERAPPHASPRIO`, which Microsoft documents as equal to
  `E_ACCESSDENIED`. It is the documented answer for a `DISCL_FOREGROUND`
  device whose window is not in the foreground.
  `sdk/win32/input/directinput.c` `acquire_call` answers it the same way:
  its record's reason 2 is "the foreground is not the window", and Wine's
  dinput behaves the same. The game's retry then succeeded. Conformant.

## 5. Diagnostics added (directive item 4)

The trial log could not show which block was read again, nor any Direct3D
device call. Two bounded records now show both.

### `[win32] file-load-pattern`

One more line in each file-load interval record that has reads (published
with the other `file-load*` lines, every 4 s or at close):

```
[win32] file-load-pattern pid=50 file=12 seq=7 last=8390656 last_bytes=239616 last_reads=880 prev=0 prev_bytes=0 prev_reads=0
```

**Fields.**
- `last`, `last_bytes`: the most recent distinct (offset, size) read.
  `last_reads`: its reads in the interval.
- `prev`, `prev_bytes`, `prev_reads`: the distinct pair read before it.
- Constant work per read. 32 bytes in `struct w32_file_profile`. A Win32
  object is now 236 bytes on i686 (was 204).
- A new i686 static assertion keeps the object within the kernel heap's
  256-byte class with its header. 268 bytes would have doubled every
  object's block.

**Reading it.**

| Pattern | What the line shows |
| --- | --- |
| One block read again | `last_reads` close to the interval's `reads` |
| A dictionary and a model in turn | `last_reads + prev_reads` close to `reads`, about half each |
| A scan | `last_reads=1` |

`last/2048` and `last_bytes/2048` are the sector offset and size of the
block in gta3.img. The `gta3.dir` entry (offset, size and name in sectors,
32 bytes per entry) names the dictionary or model. That lookup is done on
the owner's copy; the file never leaves the machine.

### `[win32] d3d-query` device failures

`d3d8.dll` (platform patch, `third_party/wine9-d3d/README.md` "fx-gtatexconv")
records each failed `CreateTexture`, `LockRect` (texture level),
`BeginScene`, `Present` and `Reset`, and each `TestCooperativeLevel` answer
other than D3D_OK. The record uses the existing `d3d-query` channel: once
per distinct call, arguments and result, as a deciding answer, within the
DLL's 96 + 16 slots and the kernel's 128 + 16 records.

**Encodings.**
- `CreateTexture`: `args=width<<16|height:levels:format`,
  `values=usage:pool:device_state:0`.
- `LockRect`: `args=level:flags:rect_given`,
  `values=format:width<<16|height:pool:usage`.
- `BeginScene`, `Present`, `TestCooperativeLevel`: `values=device_state:...`.
- `Reset`: `args=width<<16|height:format:windowed<<16|swap_effect`,
  `values=depth_format:back_buffers:device_state:0`.

The kernel's `d3d_query_apis` table names the six calls.

**What the next T23 log answers.**
- Which block is read again (file-load-pattern).
- Whether a texture call fails, with which format, size and HRESULT. For
  example `E_OUTOFMEMORY` or `D3DERR_OUTOFVIDEOMEMORY` points at memory,
  `D3DERR_INVALIDCALL` at a format or size.
- Whether frames stop because the device is lost (`TestCooperativeLevel`
  or `Present` answering `D3DERR_DEVICELOST`/`DEVICENOTRESET`) or because
  `BeginScene` fails.

## 6. Result

No CiukiOS common-layer defect was reproduced in the conversion's file or
Direct3D sequences. The directive forbids a GTA III special case and asks
for a fix in the common layer, so no behaviour fix was made. The loop's
exact call is left to the two records above, which the next T23 log will
carry.

## 7. Decisions for the lead

1. The Windows deviations of §4.1: should a synchronous handle's pointer
   move after a positioned read, and should a positioned read at end of
   file answer FALSE/`ERROR_HANDLE_EOF`? Both are common-layer changes
   outside this loop, with their own regression risk for programs that run
   today.
2. The +32 bytes per Win32 object: within the heap class, and now asserted.

## 8. Round 2 (lead decisions of 2026-12-20 04:00)

Written 2026-12-20 by the implementer. Host evidence only, as in round 1.

### 8.1 Sources

- Wine 10.0, `dlls/kernelbase/file.c` (`ReadFile`, `GetOverlappedResultEx`)
  and `dlls/ntdll/unix/file.c` (`NtReadFile`, `NtWriteFile`): a read with an
  OVERLAPPED that returns `STATUS_END_OF_FILE` is FALSE with
  `ERROR_HANDLE_EOF`; without one it is TRUE with 0 bytes. On a handle
  opened without `FILE_FLAG_OVERLAPPED`, a read or write at an explicit
  offset sets the position to offset + bytes (`lseek(offset + result)`).
  Upstream: https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/kernelbase/file.c
  and https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/ntdll/unix/file.c
  (read from the local wine-10.0 source tree).
- Wine 10.0 conformance tests, which run on Windows and mark old-Windows
  answers with `broken()`:
  - `dlls/ntdll/tests/file.c` `test_read_write`: on a synchronous handle,
    `ReadFile` with an OVERLAPPED at the end returns FALSE,
    `ERROR_HANDLE_EOF`, 0 bytes, `Internal == STATUS_END_OF_FILE`,
    `InternalHigh == 0`; a 0-byte read there returns TRUE with
    `STATUS_SUCCESS`; without an OVERLAPPED it returns TRUE with 0 bytes and
    the last error untouched. On an overlapped handle the same read returns
    `ERROR_IO_PENDING`, "broken" `ERROR_HANDLE_EOF` before Vista, and then
    `GetOverlappedResult` FALSE, `ERROR_HANDLE_EOF`, 0 bytes,
    `Internal == STATUS_END_OF_FILE`. A plain `ReadFile`/`WriteFile` (no
    OVERLAPPED) on an overlapped handle is `ERROR_INVALID_PARAMETER`.
  - `dlls/kernel32/tests/file.c` `test_overlapped_read`, GTA III's own flags
    (`FILE_FLAG_OVERLAPPED | FILE_FLAG_NO_BUFFERING`): at the end "Win8+
    return ERROR_IO_PENDING like stated in MSDN, while older ones return
    ERROR_HANDLE_EOF right away". Windows XP is one of the older ones.
  - `dlls/kernel32/tests/file.c` (the `SetEndOfFile` test): a synchronous
    handle's `ReadFile` with an OVERLAPPED past the end is FALSE,
    `ERROR_HANDLE_EOF`, 0 bytes, `Internal` `STATUS_PENDING` or
    `STATUS_END_OF_FILE`, `InternalHigh` 0.
- Microsoft's FAT driver sample, fastfat (`filesys/fastfat/read.c` and
  `write.c`, https://github.com/microsoft/Windows-driver-samples): for a
  file object opened for synchronous I/O, `CurrentByteOffset = StartingVbo +
  (NT_ERROR(Status) ? 0 : bytes)` after a read or write that was not
  posted; a read starting at or after the file size is `STATUS_END_OF_FILE`.
- Microsoft Learn (checked 2026-12-20):
  - ReadFile, https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile:
    "If a read operation on a file begins at or beyond the end of the file,
    then the read operation fails with the error ERROR_HANDLE_EOF. If a read
    operation on a file begins before the end of the file, but the read
    operation extends past the end of the file, then the read operation
    succeeds"; for synchronous handles, "If lpOverlapped is not NULL, the
    read operation starts at the offset that is specified in the OVERLAPPED
    structure ... The system updates the OVERLAPPED offset and the file
    pointer before ReadFile returns."
  - WriteFile, https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-writefile:
    for synchronous handles with an OVERLAPPED, "The system updates the
    OVERLAPPED Internal and InternalHigh fields and the file pointer before
    WriteFile returns."
  - Testing for the End of a File,
    https://learn.microsoft.com/en-us/windows/win32/fileio/testing-for-the-end-of-a-file:
    a synchronous read at the end returns TRUE with 0 bytes; an asynchronous
    one reports `ERROR_HANDLE_EOF` from ReadFile or GetOverlappedResult.
- re3 `src/core/CdStream.cpp` and `src/core/Streaming.cpp` (the mirror of
  §2, behaviour only, no code copied).

### 8.2 How CdStream reports a failed or short read to the game

In the mode the trial shows (asynchronous: the probe read on the first
handle returned TRUE, then the reader thread does positioned reads, no
SetFilePointer):

1. The reader thread calls `ReadFile(h, buffer, sectors * 2048, NULL, &ov)`
   with `ov.Offset = sector * 2048`, `OffsetHigh` 0 and `hEvent` NULL (the
   channel table is zero-filled once and the event is never set).
   - TRUE: the request is done (`STREAM_NONE`). The byte count is never
     read, so a short read is a success and the buffer's tail keeps the
     previous request's bytes.
   - FALSE with `ERROR_IO_PENDING`: `GetOverlappedResult(h, &ov, &n, TRUE)`;
     TRUE is done, FALSE is `STREAM_ERROR`.
   - Any other FALSE: `STREAM_ERROR`.
2. `CdStreamSync` waits on the channel's semaphore while the request is
   pending and returns that status.
3. `CStreaming::LoadAllRequestedModels` repeats `CdStreamRead` and
   `CdStreamSync` for the same request while `CdStreamSync` is not
   `STREAM_NONE`: a read the game treats as failed is read again for ever,
   with no frame drawn. The streaming path (`ProcessLoadingChannel`) turns
   the same status into a channel error and `RetryLoadFile`.

**What CiukiOS answered.** kernel32 `io()` returns FALSE only when the
kernel's read fails, and the kernel counts every such failure in the
interval's `errors=`. The trial's windows had `errors=0` and
`requested == bytes`: every ReadFile returned TRUE with its full count, so
CdStream reported success for every request and its inner retry was not
the loop. Neither deviation of round 1 was reachable there: no read met the
end of the archive (that read is now FALSE with error 38, and before round
2 it was a 0-byte TRUE, which would have shown as `requested > bytes`), and
the game's handle is overlapped, which keeps no file pointer. The loop is
still a correctly read request that the game rejects and requests again
(§3, the outer loop), and round 1's records will name it.

**After round 2.** A request at or after the end now fails as on Windows
XP: `STREAM_ERROR`, the inner loop. Before, the same request returned TRUE
with 0 bytes and the game parsed the stale buffer, which for a texture
dictionary is a load failure and the outer loop. Either way the game loops,
as it would on Windows; the difference for the next trial is that each such
read is now counted (`errors=` in file-load-io) and named by a
`[win32] file-fail ... api=ReadFile ... error=38 path="...GTA3.IMG"` record.

### 8.3 Changes

**Decision 1, end of file** (`src/kernel/proc/win32/files.c`, the
W32_F_READ/W32_F_WRITE relay). A positioned read (KERNEL32's flag 0x10000)
of at least one byte that starts at or after the end of a file answers
`ERROR_HANDLE_EOF` (38) with 0 bytes, on either handle kind. A read crossing
the end still returns its short count; a 0-byte read succeeds; a read at the
file pointer (no OVERLAPPED) still answers TRUE with 0 bytes. Only files
(`PX_FILE`) change; devices keep their answers.

KERNEL32 `io()` (`sdk/win32/kernel32/files.c`) completes that answer as
`Internal = STATUS_END_OF_FILE` (0xC0000011), `InternalHigh = 0`, the event
set, `*lpNumberOfBytesRead = 0`, FALSE with last error 38;
`GetOverlappedResult` then answers FALSE, 38, 0 bytes (`io_status.h` maps
0xC0000011 to 38 for both GetOverlappedResult paths; the fallback in
files.c now reports `InternalHigh` for every completed status, as Wine and
npipe.c do). Windows XP's overlapped handle fails the call at once, as here,
but leaves `Internal` at `STATUS_PENDING` and the event reset; a
`GetOverlappedResult` after it would wait for ever. The completed state is
the one the synchronous handle shows on XP and the one Vista and later
report through `GetOverlappedResult`, so it serves every caller. Other
failures keep the private `0xC007xxxx` encoding.

**Decision 2, the file pointer.** The kernel now records
`FILE_FLAG_OVERLAPPED` on the Win32 file object (`w32_object.u.file.overlapped`,
set at CreateFile; objects made from a native descriptor are synchronous).
After a positioned read or write on a file whose object is not overlapped,
the description's position is offset + bytes transferred, also at and past
the end (offset + 0); a failed transfer leaves it (Wine). An overlapped
object's pointer stays. Writes are included: fastfat's write path and
Wine's `NtWriteFile` apply the same rule, and WriteFile's documentation
gives synchronous handles the same position semantics.

**Decision 4, created files.** A new record, published like the file-fail
records:

```
[win32] file-create pid=50 tid=79 handle=1c disposition=2 existed=0 creates=1 path="C:\Programs\Rockstar Games\GTAIII\MODELS\TXD.IMG"
[win32] file-create-limit pid=50 tid=79 paths=16
```

- When: a successful CreateFile that created or truncated a file
  (`CREATE_NEW`, `CREATE_ALWAYS`, `TRUNCATE_EXISTING`, `OPEN_ALWAYS` of a
  missing file), inside the folder of the process's executable or below it
  (`native_image`, compared without case). Never a drive root, a device,
  another folder or a failed open.
- Privacy: the normalized drive path quoted by the file-fail quoting
  (control bytes and quotes replaced, a long path keeps its tail); only the
  program's own folder. The tester filter keeps such a path whole and still
  scrubs a path in a user's documents (test below).
- Bounds: per process, the first create of each of 16 distinct paths
  (case-blind key), the same path again at creates 2, 4, 8, ...; at the
  first distinct path past 16, one `file-create-limit` record; nothing after
  it. At most 32 records per path (creates 1, 2, 4, ..., 2^31; the count
  saturates), so at most 16 × 32 + 1 lines per process; each line is at
  most 252 bytes.
- Storage: `struct w32_process` gains 136 bytes (1,020 → 1,156 bytes on
  i686), still in the kernel heap's 2,048-byte class. The Win32 object gains
  4 bytes (236 → 240; 248 with the heap header, the 256-byte class), checked
  by the existing i686 assertion.
- `apps/hwreport/log_schema.inc` regenerated: two templates, four keys.

`handle=` names the handle. The file-load records' `file=` field carries
`w32_object.id`, which no code sets for file objects, so it is always 0;
the next trial cannot tell two handles on one file apart by it (§8.6).

### 8.4 Host tests

- `tests/host/fs/gtaimg.py` (`gtaimg_paths.c`, the production Win32/VFS/FAT
  path, three geometries) gains:
  - `end_of_file`: on GTA III's handle (NO_BUFFERING|OVERLAPPED|RANDOM_ACCESS),
    reads exactly at the end, after it and at `OffsetHigh` 1 answer 38 with 0
    bytes and the pointer unmoved; a crossing read returns its short count
    and the exact bytes; a 0-byte read at the end succeeds; the archive's
    last 117 sectors read exact. One file-fail record names the first
    end-of-file read and folds the others; the interval record counts
    `reads=6 errors=3`, `requested` above `bytes`. On a synchronous handle
    the positioned read at the end answers 38 and the pointer reads (cached
    and complete paths) at and past the end answer 0 bytes without error.
  - `positioned_pointer`: on a synchronous handle a positioned read moves
    the pointer to offset + bytes (5 sectors at sector 3 → 8 sectors, and
    the next plain read continues there with the right bytes), over relay
    chunks, crossing the end (→ the end), past it (→ the offset) and with 0
    bytes (→ the offset); GTA III's overlapped handle keeps its pointer;
    TXD.IMG's synchronous writer moves its pointer with positioned writes,
    an overlapped writer does not, and the file reads back exact.
  - `create_records`: TXD.IMG created by CREATE_ALWAYS gives the exact
    record; the same name in lower case is creates=2 existed=1; creates 3
    and 5-7 are silent, 4 and 8 recorded; OPEN_EXISTING and OPEN_ALWAYS of
    an existing file give none; OPEN_ALWAYS of a missing file
    (disposition=4 existed=0), TRUNCATE_EXISTING (5, existed=1) and
    CREATE_NEW (1) are recorded, a second CREATE_NEW is a file-fail record
    (error 80) only; files outside the folder, at the root and the NUL
    device give none; a 204-character name keeps its tail within 256 bytes;
    16 paths, then exactly one limit record; no record for an image at a
    drive root or without an image path; `image_folder_holds` cases.
- `tests/host/win32/kernel32_file_wrappers.c` (`test_kernel32`
  `test_file_wrapper_transport`): GTA III's exact call,
  `ReadFile(h, buffer, n * 2048, NULL, &ov)` with `hEvent` NULL: inside the
  archive TRUE, `Internal` 0, `InternalHigh` = bytes, GetOverlappedResult
  TRUE; at the end FALSE, 38, `Internal` 0xC0000011, `InternalHigh` 0, no
  event call, GetOverlappedResult FALSE/38/0, and CdStream's decision
  (`STREAM_ERROR`); with an event and a byte count: 0 bytes and the event
  set; a 0-byte read and a read without OVERLAPPED stay TRUE; a failed
  write keeps the private encoding.
- `tests/host/win32/io_status_test.c` (`test_ntdevice`
  `test_device_completion_status_decoding`): npipe.c's production
  `k32_overlapped_result` decodes 0xC0000011 as 38 with `InternalHigh`.
- `tests/host/test_testerlogs.py`
  `test_gtatexconv_round2_create_and_eof_records_survive_the_filter`.

### 8.5 Not changed (decisions for the lead)

- A plain `ReadFile`/`WriteFile` (no OVERLAPPED) on a handle opened with
  `FILE_FLAG_OVERLAPPED` is `ERROR_INVALID_PARAMETER` on Windows (Wine's
  `test_read_write`; NT has no file position for it). CiukiOS still serves
  it at the pointer. The kernel now knows the flag, so the change is one
  condition, but it can break a program that works today.
- The H1 installer fixture (`tests/host/win32/installers/host_services.py`)
  models W32_F_READ in Python and keeps the old answers (0 bytes at the end,
  no pointer move). Its section emulation (`h1_services.c`) reads files with
  positioned reads inside the file, so the end-of-file answer does not reach
  it; moving the pointer in the model would move it for a file mapping,
  which Windows does not. Left as it was.

- **Which CdStream mode GTA III would take on Windows 98.** CiukiOS reports
  Windows 98 (`test_kernel32` `test_windows98_version_identity`), but it
  serves overlapped reads on disk files with NT semantics, so GTA III's
  start-up probe (one overlapped 1-sector read of `MODELS\GTA3.IMG`,
  `ReadFile(h, buffer, 2048, NULL, &ov)`, re3 `CdStreamInit`, read for
  behaviour only) succeeds and the game streams in its overlapped mode.
  The Win32 SDK's ReadFile page of the Windows 98 era (archived copies:
  <https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/filesio_39id.htm>,
  <https://www.cs.rpi.edu/courses/fall01/os/ReadFile.html>, both fetched
  2026-12-20, identical text) says "Windows 95 does not support asynchronous
  read operations on disk files." and, of `lpNumberOfBytesRead`, "Windows 95
  and Windows 98: This parameter cannot be NULL." The page states the
  asynchronous limit for Windows 95 only, and neither copy names the error
  either case returns. If the probe fails, as those two rules suggest for
  Windows 98, re3 reopens the archive without `FILE_FLAG_OVERLAPPED` and its
  reader thread uses `SetFilePointer` + `ReadFile(h, buffer, n, &read, NULL)`.
  In that mode a failed or short read leaves the channel's status at
  `STREAM_NONE`: no read is ever retried by the inner loop, and a read at
  the end is TRUE with 0 bytes. CiukiOS thus puts the game in a mode that
  real Windows 98 most likely never runs it in. Round 2's ERROR_HANDLE_EOF is
  exact for that mode (XP), but on the platform CiukiOS reports, the game
  would not see it. Changing this (refusing overlapped reads on disk files,
  or a NULL byte count, for a Windows 98 identity) is a platform decision with
  regressions for programs that use overlapped file I/O today; it is not
  made here. The trial's records show it was not the loop (every read
  returned TRUE with its full count).

### 8.6 Remaining gaps

- The loop's cause is still not reproduced; the round 1 records
  (`file-load-pattern`, Direct3D device failures) and `file-create` will show
  it on the next trial.
- `file=` in the file-load records is always 0 (no id for file objects).
- No QEMU run, no image, no hardware evidence.
