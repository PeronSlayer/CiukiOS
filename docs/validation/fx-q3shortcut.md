# fx-q3shortcut: shortcut and cached-read latency

## Research and decisions

- [Microsoft IPersistFile::Save](https://learn.microsoft.com/en-us/windows/win32/api/objidl/nf-objidl-ipersistfile-save)
  specifies saving the object, with no requirement to force a device cache
  barrier. [Wine 10.0 shelllink.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/shell32/shelllink.c),
  `IPersistFile_fnSave`, saves and releases its file stream. Use ordinary
  buffered file writes for CIUKLNK3 too; propagate write and close errors.
  Explicit application `FlushFileBuffers` calls retain their durability contract.
- [Microsoft FlushFileBuffers](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-flushfilebuffers)
  documents the expense of repeated flushes. Ciuki's `file_sync_locked` commits
  the volume through `FAT_TX_COMMIT` and a shared-cache barrier. Attribute the
  syscall and the actual barrier separately, including bytes written by that
  barrier; do not weaken FAT publication ordering.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc10_6.htm`,
  “VCACHE and CDFS Supplemental Cache” (539–549), and `wrkc10_7.htm`,
  “File System Drivers” (25–43): VFAT shares the dynamic cache and lazy writes.
  [Microsoft file caching](https://learn.microsoft.com/en-us/windows/win32/fileio/file-caching)
  also distinguishes resident reads from device access. Keep the shared cache,
  instrument hits in the caller's filesystem request, and test a warm read
  with zero transport commands. The latency bounds are Ciuki model criteria,
  not timing guarantees stated by Microsoft.
- [Wine 10.0 apartment.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/combase/apartment.c),
  `apartment_createwindowifneeded`, creates `OleMainThreadWndClass` with style
  zero and parent `HWND_MESSAGE` (-3).
  [Microsoft window features](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features)
  specifies that message-only windows remain invisible, outside the top-level
  enumeration and broadcast domain. This identifies the upstream apartment
  window class; the old serial record contains no class name and cannot prove
  that a particular titleless window was this class. Handle the sentinel and
  log the class at creation. Ordinary hidden windows must also be hidden in
  the first desktop CREATE, before any focus decision.

## Attribution and acceptance

The previous image's `3afbd877` records show 263–450 ms reads but omit cache
hits and syscall/wait attribution. They cannot distinguish a cold transport,
cache admission, speculative planning, or rescheduling. New evidence must
identify these before claiming the 36-second sequence is resolved.

On the QEMU TCG acceptance profile only, a not-responding interval may be
reported without failing when the window's owning thread has complete activity
coverage showing no blocked time and predominantly user CPU work. An
overlapping syscall over 250 ms, filesystem/drive/lock/server wait, suppressed
attribution, or missing evidence fails. Correlation uses guest monotonic times,
PID and TID, never just adjacent serial lines or another thread's CPU share.
Hardware keeps the unmodified trial limit. Raw gap records and CPU splits
remain in the acceptance result.

Host verification and unresolved guest evidence are recorded in
`build/codex/fx-q3shortcut-report.md`; the lead runs `acc-quake3`.

The `CIUKLNK3` save body contains only serialization and file calls. It does
not synchronously notify the desktop or extract icons. `px_changed_locked`
updates resident node metadata; it does not call the G18 desktop snapshot or
wait for its worker. `u32_window_icon` already rejects uncaptioned helper
windows and caches executable-resource extraction per process. Message-only
creation now avoids the desktop surface and all icon publication entirely.
Thus the old shortcut phase cannot be assigned to G18 or icon extraction
from its file timestamps alone; the new per-call and barrier records are the
necessary discriminating evidence.

The shell Save model charges file-open 1000 us, write 500 us plus 1 us per
sector, close 500 us, and a forced barrier 100000 us. It tests the shell's
buffering decision independently of filesystem durability. The production
VFS warm-read model charges actual cache hash probes at 1 us and a sector
copy at 1 us, while asserting no transport, barrier or wait. Neither model
is an end-to-end guest timing measurement, and removing the shell's explicit
flush does not remove FAT's ordered publication barriers.

## Record contract

- `[win32] syscall-slow`: `pid`, `tid`, kernel `task`, `name`, transport
  `op`/`action`, guest `start_ms`/`end_ms`, `ms`, `wait`, `blocked_ms`.
  Eight per thread per two seconds; `syscall-suppressed` preserves count/max
  and the affected guest interval. A `wait=none` slow call still fails the
  acceptance rule: it may have done kernel work or waited to run.
- `[win32] activity`: same identities and interval, `user_ms`, `kernel_ms`,
  `blocked_ms`. CPU values are PIT samples; blocked intervals are accumulated
  at scheduler block/wake boundaries. This uses no new public ABI.
- `[win32] read`: completed `bytes`, real `cache_hits`, wait kind and
  `wait_us`, error and whole-call interval. `[win32] flush`: actual barrier
  `bytes`, total `barrier_ms`, wait kind, error and whole-call interval.
  Read/flush and `[storage] barrier` output is rate limited and available in
  normal boots, independent of verbose diagnostics. Barrier records identify
  the task and include `bytes`, duration and error after releasing the cache.
- `[user N] [user32] create`: PID/TID/HWND, parent, printable class token,
  requested visibility. `[user N] [desktop] window-thread`: desktop window
  ID to PID/TID/HWND association. The latter links a desktop gap to the
  correct thread, rather than the most CPU-active process thread.

Message-only helpers have no desktop window. Ordinary hidden windows are
hidden at first CREATE and stay outside regular desktop ping/backpressure
liveness checks; hiding clears stale ping state before a later show.

The syscall policy also wraps native IPC, Sleep and file calls made by a
Win32 task. These paths are used by USER's desktop transport and bypass call
96. Native calls use a private diagnostic operation tag and their original
syscall number as `action`; ordinary native tasks remain on the original
path, and call 96 is recorded exactly once. Host replay checks the native
IPC wait class, unchanged return value, short-call threshold and both
exclusion paths.
