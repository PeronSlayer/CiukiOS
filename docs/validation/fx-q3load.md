# fx-q3load validation: Quake III single-player map load (46 s on the trial machine)

Directive: `docs/directives/fx-q3load.md`. Implemented on 2026-12-04 in `wt/q3load`
(base `wt/beta-img53L`, `d3639f544`). Host evidence only; the trial-machine records to
check are listed at the end.

## Evidence

Trial netlog of package upd13f (private; read in place, summarised here, not quoted).
Quake III 1.32 loads the single-player map `q3dm3` in 46 s. The log shows three phases.

### Phase 1, 12 s: the pk3 directories are read again

- The `[win32] file-cost-window` records of the game's main thread cover 66,151 file calls
  and 6.5 s spent inside them. In the first 4 s window there are 26,444 calls, half
  `ReadFile` and half `SetFilePointer`, 2.5 s in total: 95 µs per call. The chain and FAT
  counters of the window are near zero: every byte came from the cache.
- The `file-cost-window-work` record of that window gives 10.5 filesystem lock
  acquisitions and 30 request-scope lookups per call.
- The kernel samples of the same seconds (`[3d] prof64`, resolved with the symbol map of
  the build) lie where interrupts are enabled again after an IF-clear section:
  `fs_request_current`, `fs_lock_take`, `fs_lock_drop`, `wait_wake`, `fs_request_leave`,
  `fs_request_enter` and `fs_request_check` hold about 1,380 of the samples those records
  list; `memcpy` holds 91. A profile tick that arrives while IF is clear is delivered at the
  instruction that sets IF, so these sites stand for the time spent inside the sections.
  The work itself (cache lookup, copy) is small.
- Every outermost `irq_save`/`irq_restore` pair is timed (`crit_begin`/`crit_end`,
  `src/kernel/core/timing.c`): two `RDTSC`, the latency bookkeeping and
  `cpu_irqoff_begin`/`cpu_irqoff_end`. A call made about 90 such sections.

### Phase 2, 21 s: no file call and no frame

- The `[3d] second` records count no frame for 21 s.
- The main thread's `[win32] activity` records show, each second, 390–480 ms of user time
  and about 300 ms blocked, the longest wait a sleep. `[3d] ops` counts about 800 channel
  receives, 300 sleeps and 265 channel sends a second.
- The `[desktop] lease` records count 520–540 messages of the game every 2 s, nearly all
  of opcode 135, and the desktop busy for 43 % of the time answering them.
- Opcode 135 is `DESK_V3_THREAD_INPUT` (`apps/desktop/protocol.h`): USER's request for a
  thread's input record.
- The user-mode samples of the game are not in `quake3.exe`. They are in the built-in
  DLLs: `user32.dll` `w32_copy` and `w32_fill`, the EDIT control's `layout`,
  `client_screen`; `gdi32.dll` `glue_spare_save`/`glue_spare_restore`, `solid_rect`,
  `pattern_rects_32` (the dithered track of a scroll bar).

So the main thread was inside USER's EDIT control, painting a scroll bar and asking the
desktop for its input state, with a 1 ms sleep per request while the desktop took a turn.

### Phase 3, 7 s: the client game loads

File reads and 4.8 MB of texture uploads, then play. Not examined here.

## Sources

- **Quake III Arena 1.32, GPL source** (id Software,
  <https://github.com/id-Software/Quake-III-Arena>):
  - `code/server/sv_init.c` `SV_SpawnServer`: `CL_MapLoading`, `CL_ShutdownAll`,
    `Hunk_Clear`, then `FS_Restart( sv.checksumFeed )` on every map load (not on
    `map_restart`), `CM_LoadMap`, `SV_InitGameProgs`, three settle frames.
  - `code/qcommon/files.c` `FS_Restart`: `FS_Shutdown` closes every pack, `FS_Startup`
    opens them again; `FS_LoadZipFile` walks the central directory of each pk3 twice
    (`unzGetCurrentFileInfo`, `unzGoToNextFile`).
  - `code/win32/win_main.c`: `Sys_Print` calls `Conbuf_AppendText( msg )` for every
    `Com_Printf`. The only `Sleep` of the main loop is `Sleep( 5 )` while minimized or
    dedicated, so the sleeps of phase 2 are not the game's.
  - `code/win32/win_syscon.c`: the console is a top-level window with an EDIT child
    created `WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_BORDER | ES_LEFT | ES_MULTILINE |
    ES_AUTOVSCROLL | ES_READONLY`. `Sys_ShowConsole( 0 )` hides the top-level window.
    `Conbuf_AppendText` sends `EM_LINESCROLL`, `EM_SCROLLCARET` and `EM_REPLACESEL` for
    each message, and `EM_SETSEL 0,-1` first once the text passed 0x7fff characters.
- **Windows 98 Resource Kit** (`build/rskt/`, the owner's copy): chapter 10, "Technical
  Notes on Disk Device Support" (`wrkc10_6.htm`): "The VCACHE driver uses an improved
  caching algorithm over SMARTDrive to cache information read from or written to a disk
  drive, and results in improved performance for reading information from the cache."
  Chapter 28, "Installable File Systems" (`wrkc28_5.htm`): "The 32-bit VFAT works with a
  32-bit, protected-mode cache driver (VCACHE)." The book gives no per-call figure; the
  model taken from it is that a read of cached data is a copy from VCACHE with no disk
  request and no wait.
- **Wine 10.0** (<https://github.com/wine-mirror/wine/tree/wine-10.0>):
  - `dlls/win32u/scroll.c` `draw_scroll_bar`: `if (!is_window_drawable( hwnd, FALSE ))
    return;` before any drawing; `set_scroll_info` calls `refresh_scroll_bar` when the
    caller asked for a redraw.
  - `dlls/user32/edit.c` `EDIT_BuildLineDefs_ML( es, istart, iend, delta, hrgn )`: finds
    the line that holds `istart` and rebuilds from there, one line earlier in wrapped
    mode ("the modifications may have caused the line to wrap upwards"), and stops once
    it passed `iend`. `EDITSTATE` caches the text length (`get_text_length`,
    `text_buffer_changed`). `EDIT_SetCaretPos` tests `EF_FOCUSED`, a flag kept from
    `WM_SETFOCUS`/`WM_KILLFOCUS`; it does not call `GetFocus`.
  - `dlls/win32u/input.c` `NtUserGetKeyState`: reads the thread's key state from the
    shared input object and makes a server request only when that object asks for a
    synchronisation.
- **Microsoft Learn**, [GetFocus](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getfocus):
  "Retrieves the handle to the window that has the keyboard focus, if the window is
  attached to the calling thread's message queue." The state belongs to the thread's
  queue; `AttachThreadInput` is what shares it with another thread.
- **Windows 95/98 V86 sessions and NT NTVDM**: not involved. Quake III is a Win32
  program; nothing here concerns a DOS session.

## Causes

1. **Cached `ReadFile`/`SetFilePointer` cost about 95 µs** (`src/kernel/proc/win32/files.c`
   `file_call`, the relay of a call on a handle). A seek took the VFS namespace three
   times and a read four times: the relay turn of the description, the operation, the
   reader's unlocked phase (`vfs_read_identity_lent_locked`), the interval totals. Each
   hold was `vfs_lock`/`vfs_unlock` with a reservation request, a nested request scope and
   an identity-lock round trip for diagnostics that had nothing to publish. Each of the 30
   `fs_request_current` calls walked the scope list inside its own IF-clear section, and
   each lock was two sections to take and two to release. All of them are timed.
2. **The 21 s phase** is USER, in three parts:
   - `GetFocus`, `GetActiveWindow`, `GetCapture`, `GetKeyState` and `GetKeyboardState`
     (`sdk/win32/user32/input.c`) made a synchronous `DESK_V3_THREAD_INPUT` request for
     every call. The EDIT control asks for the focus in `place_caret`
     (`sdk/win32/user32/controls.c`) on each of the three messages Quake III sends per
     logged line. The request waits in 1 ms sleeps (`sdk/win32/user32/desktop.c`
     `u32_wire_token`) while the desktop takes a turn.
   - `SetScrollInfo` (`sdk/win32/user32/scroll.c`) painted the window frame and the
     scroll bar through GDI although the console is hidden.
   - The EDIT control measured the whole text (`w32_strlen`) on every message and laid
     all of it out again on every `EM_REPLACESEL`.

   The log does not say how many lines the game logged. At three requests per line the
   265 requests a second are about 88 lines a second.

## Decisions

### 1. A cached `ReadFile` or `SetFilePointer` holds the namespace once

`cached_handle_call` (`src/kernel/proc/win32/files.c`) serves `SetFilePointer`, and a
`ReadFile` of at most 2,040 bytes (`KHEAP_MAX_REQUEST`, one relay piece from the kernel
heap) at the file pointer, on a FAT file, inside one `vfs_lock(v,0)`. A larger read was
tried in several pieces under one hold and dropped: each piece repeats the identity
check, the stream training and a `cache_peek` per sector, and a 4,096-byte read then took
15 lock acquisitions against 12 for the complete path (the same unaligned reads).

- **The read** is `file_read_cached_locked` (`src/kernel/proc/fdtable.c`) and
  `vfs_read_identity_cached_locked` (`src/kernel/fs/vfs.c`). They apply the checks of the
  complete path in the same order: mount, media generation, identity liveness, access
  mode, the caller's current rights (`file_description_authorize_locked`), mandatory
  byte-range locks. Admission is `reader_admitted()`, the same rule.
- **The bytes** come through a private cache-only view (`fat_volume.cache_only`, which the
  guarded lookups already use): every data sector is `cache_peek`, which copies a
  resident, settled sector and never waits, fills, evicts or issues I/O. `read_span`
  (`src/kernel/fs/fat.c`) now takes data sectors through `readsec` in such a view.
- **No FAT link is decoded.** The view's cached-work budget is spent, so the clusters come
  only from the cursor's verified runs. A read that needs a chain walk goes to the
  complete path, which walks once and teaches the cursor. (A walk begun in the cached
  path and repeated in the complete path broke fx-q3io's per-read bound: found by
  `tests/host/fs/q3io.py` and `chaincache.py`, fixed before this record.)
- **Anything else goes to the complete path, unchanged**, with nothing consumed: a cache
  miss, a cluster the cursor does not map, a relay turn in flight on the description, in-flight I/O on it, a conflicting
  reservation or mutation, a mapped view of the file (`w32_file_mapped`: the complete path
  flushes its dirty pages first), a positioned (overlapped) read, a read above 2,040
  bytes, a network or read-only-provider file, and every condition that ends in an error.
- **Serialization of duplicated handles** is kept: the single hold spans the whole
  operation, and `win32_relay_active` sends the call to the complete path.
- **Read-ahead** is still trained: the cached read calls `fat_read_stream` with the
  description's stream, as the complete path does.
- Storage safety is not involved: the path reads only. No write, barrier, transaction or
  publication order changed.

### 2. Fewer IF-clear sections in every file call (common layers)

- `fs_request_current` (`src/kernel/fs/blkreq.c`) reads the running task's innermost
  scope (`task.fs_scope`, linked by `fs_request_enter`/`leave` through the new
  `fs_request_scope.outer`) with no section. It is the entry the list walk returned.
- `fs_lock_take` (`src/kernel/fs/fs_port.h`) takes a free lock in one section
  (`fs_lock_try_take`); `fs_lock_drop` wakes the queue only when a waiter is linked. A
  waiter links itself and tests its ticket inside one section (`sync.c wait_until`), so
  none is lost.
- `vfs_unlock`'s `diagnostics_publish` returns at once when there is no long hold, no
  recorded wait, no suppressed record owed a summary (`vfs.diagnostic_owed`) and no new
  description fault. `vfs_reserve_locked` returns at once when no new drive is asked.

### 3. A thread reads its own input state

- The desktop says in every answer and notice whether the thread's attachment group has
  another member (`CIUKI_USER_INPUT_SHARED`, `apps/desktop/thread_input.h`
  `desk_ti_shared`). The bit is the desktop's; in a request it is ignored.
- `u32_input_current` (`sdk/win32/user32/runtime.c`) asks the desktop only for a thread in
  a shared group (`AttachThreadInput`). A thread alone in its group is the only writer of
  its record: its own copy is current. The desktop already notified every other member
  of each change (`thread_input_publish`).
- `u32_input_attached` answers "not attached" locally for a thread alone in its group.

### 4. A hidden window's scroll bar is not painted; EDIT appends cost their own text

- `scroll.c redraw` paints the frame only in a visible window (Wine `draw_scroll_bar`).
- `controls.c`: the text length is cached (`text_known`), `layout_from` keeps the line
  starts before the paragraph of the change, `line_of` is a binary search.

### Not changed

- The 1 ms polling wait of a synchronous desktop request (`u32_wire_token`). It is why one
  request costs 2–4 ms. Waiting on the channel instead changes every desktop request of
  every program; it needs its own directive and QEMU evidence.
- `FS_Restart` itself: the game reads its pk3 directories again on every map load on
  Windows too.
- Reads above 2,040 bytes (MSVCRT's 4,096-byte stream buffer) keep the complete path; they
  gain only from decision 2. Serving them from the cache in one piece needs a relay that
  is not a contiguous PMM run.

## Host evidence

`tests/host/fs/q3load.py` (24 MiB seeded file on FAT32 with 4 KiB clusters, 320 KiB
"central directory", four warm passes, 16,888 seek and read pairs). Counters are exact;
host times vary with the load of the workstation and are not gated.

| Call | Namespace holds | Filesystem locks | Scope lookups | Host µs (-O2, no sanitizer) |
| --- | :---: | :---: | :---: | :---: |
| `SetFilePointer`, base `d3639f544` | 3 | 7 | 18 | 1.56 |
| `SetFilePointer`, complete path now | 3 | 4 | 9 | 1.21 |
| `SetFilePointer`, cached path | 1 | 2 | 5 | 0.90 |
| `ReadFile` 512, base `d3639f544` | 4 | 15 | 51 | 3.18 |
| `ReadFile` 512, complete path now | 4 | 11 | 39 | 2.69 |
| `ReadFile` 512, cached path | 1 | 4 | 12 | 1.63 |
| `ReadFile` 2,040, complete path now | 4 | 12 | 46 | 3.22 |
| `ReadFile` 2,040, cached path | 1 | 7 | 15 | 2.14 |
| `ReadFile` 4,096 (complete path, as before) | 4 | 8 | 31 | 2.6–2.9 |

The base rows were measured once, before the changes, on a loaded workstation; the other
rows are from one build that runs both paths (`q3load.py --timing`), three runs within
0.05 µs.

The trial's average of 10.5 locks and 30 scope lookups per call matches the base rows
(11 and 34.5). In the kernel a scope lookup no longer opens an IF-clear section, a free
lock is one section to take and one to release, and the cached path enters one request
scope. The sections per call fall from about 90 to about 10 for a seek and 20 for a read.

USER (`tests/host/win32/user32/q3load_test.inc`, inside `test_production_user32`, with
the desktop's thread-input service connected and the console shown once and hidden, as
Quake III does):

| Hidden console | Appends | Thread-input requests | Device contexts | Characters laid out |
| --- | ---: | ---: | ---: | ---: |
| As before (`u32_before_q3load`) | 100 | 300 | 300 | 115,195 (the whole text each time) |
| Now | 1,500 | 0 | 0 | at most 114 per append |

Three requests and three frame repaints per logged line is the base behaviour. With 265
requests a second on the trial machine, the game logged about 88 lines a second. The
line table of the incremental layout is compared with a complete layout after 1,500
appends and after replacements inside the text.

## To confirm on the trial machine

Load a single-player map in Quake III and read the netlog:

- `[win32] file-cost-window` of the game during the load: the time per call (`ms` over
  `calls`) falls from about 95 µs toward 15–20 µs; in `file-cost-window-work`, `locks` per
  call falls from 10.5 to about 5 and `scopes` per call from 30 to at most 13.
- `[win32] file-cost-window-cached` (new record): `cached` far above `complete` while the
  pk3 directories are read.
- `[win32] file-load ... name=pak0.pk3`: a directory scan (`start_ms` to `end_ms`) falls
  from 4.2–4.5 s to about 1 s.
- `[desktop] lease` during the load: the count after `top=135:` near zero instead of
  520–540 per 2 s, and `busy_us` far below 865,000.
- `[3d] ops` of the game: no longer about 265 `65535.63` (CHANNEL_SEND) and 300 `65535.4`
  (SLEEP_MS) a second while loading.
- `[gl] second` at the end of the load: `ms` far below 39,546.
- The whole load, from the menu to the first frame of the map: the 46 s should lose most
  of the 21 s of phase 2 and several seconds of phase 1.
- No new `[storage] vfs_hold`, `vfs_wait` or `vfs_contention` records and no
  `vfs_description fault`, compared with upd13f.
