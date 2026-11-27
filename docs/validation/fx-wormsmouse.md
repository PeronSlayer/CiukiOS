# fx-wormsmouse — Worms Armageddon gameplay: the mouse "jumps" suddenly

Directive: `docs/directives/fx-wormsmouse.md`. Evidence: trial upd12t, boot log
`boot-000081-worms.log` (Worms Armageddon pid 46), kept privately in `legacy/local/physical/`; the
program's binaries are the private copies in `legacy/local/worms/` (read only, never in the tree).
Host evidence only (no QEMU, no image build): the T23 confirmation is still to be done.

## What wa.exe does (read from the private copy, objdump)

- Imports: USER32 `GetCursorPos`, `SetCursorPos`, `SetCapture`, `ReleaseCapture`, `ShowCursor`,
  `LoadCursorA`; no DirectInput.
- Game window procedure, WM_MOUSEMOVE branch at `0x48b060`: `x = LOWORD(lParam)`, `y = HIWORD(lParam)`;
  if `x == centre.x && y == centre.y` the message is ignored; otherwise the procedure adds `x - centre.x`
  and `y - centre.y` to two accumulators (the camera), stores wParam and calls `SetCursorPos(centre)`
  (`0x48b0e2`). At the start of a game (`0x48b293`) it calls `ShowCursor(FALSE)` and
  `SetCursorPos(centre)` (`0x48b2a6`), zeroes the accumulators and enters its PeekMessage loop.
  This is the classic Win9x mouse-look loop; the centre check shows the game expects the
  WM_MOUSEMOVE that SetCursorPos generates.

## Cause

- In gameplay the kernel routes the mouse (`[input] lease route=armed holder=46 relative=0 clip=0
  speed=8 arms=9 cover=0 window=5`, a captured route). While armed, the route's position in
  `proc/lease_input.c` is authoritative: the desktop no longer sees the motion.
- USER's SetCursorPos sent only `DESK_V3_WARP` to the desktop. The desktop moved its own copy of the
  pointer; nothing moved the route's position (a renewal keeps the kernel position, and the WARP was no
  renewal). The trial's lease records show the WARPs arriving (`top=68:85`, `68:152`, `68:105` per 2 s:
  opcode 68 is `DESK_V3_WARP`) with no change of the route.
- So every routed MOTION record carried the route's position, never recentred: each WM_MOUSEMOVE gave
  the game the whole distance from the centre since the route was armed. A steady hand moving 2 counts
  a packet gave the camera 2, 4, 6 ... per message; at the screen edge the clamped position gave 319 per
  message. This is the "acceleration" that "schizza all'improvviso".
- Candidates (b) GetCursorPos stale or lease-local: GetCursorPos returned USER's last dispatched record,
  never recentred either (a GetCursorPos-based game would run away the same way). (c) ballistics: the
  route applies the desktop's linear arithmetic once per hardware motion and axis (`ptrack_apply`,
  numerator over 8; speed 8 is 1:1), no thresholds, so a burst of packets is never multiplied; the new
  histogram proves it. (d) clip/capture: `clip=0`; not involved.
- A smaller form of the same defect exists on the desktop's path: the motion the desktop sent before it
  applied the WARP waits behind the request (win16fix `mouse_held`) and is dispatched after
  SetCursorPos with the old origin.

## Model taken (Windows 98 / Wine)

- One cursor position. Microsoft Learn: GetCursorPos "Retrieves the position of the mouse cursor, in
  screen coordinates"; GetMessagePos "Retrieves the cursor position for the last message retrieved ...
  To determine the current position of the cursor, use the GetCursorPos function"; SetCursorPos "Moves
  the cursor to the specified screen coordinates", adjusted to the ClipCursor rectangle.
- Wine 10.0 `server/queue.c`: `queue_mouse_message` adds a relative move to `desktop_shm->cursor.x/y`
  when the input is queued (no acceleration there); `set_cursor_pos` queues a WM_MOUSEMOVE at the new
  position with `always_queue = 1`; `queue_hardware_message` sets the message's x/y from the clamped
  cursor (`update_desktop_cursor_pos`) and calls `merge_message`; `merge_mousemove` merges into the
  newest queued input message when it is a WM_MOUSEMOVE of the same window (wparam, lparam, x, y, time
  overwritten). `dlls/win32u/input.c`: `NtUserSetCursorPos` is a synchronous `set_cursor` server
  request before the driver call; `get_cursor_pos` reads the desktop's shared cursor position.
  Acceleration is applied in the client before the server (`update_mouse_coords`, SPI_GETMOUSE).
- Ballistics: Microsoft Learn, mouse_event remarks: a relative motion above the first threshold is
  doubled when the acceleration level is not zero, doubled again above the second threshold at level 2,
  "up to four times"; then scaled by the mouse speed 1..20, where 10 is no change. SystemParametersInfo
  SPI_GETMOUSE (two thresholds and the acceleration) and SPI_GETMOUSESPEED (1..20, default 10).
  Windows 98 Resource Kit (`build/rskt`): `MouseThreshold1`, `MouseThreshold2`, `MouseSpeed` moved from
  Win.ini `[Windows]` to the registry (chapter 5, Table 5.10), set with the Control Panel Mouse Pointer
  Speed slider (appendix H, chapter 24).
- CiukiOS today: the desktop and the route scale linearly by `cfg_mouse_numerator((spi_speed+1)/2)/8`
  (SPI speed 10 gives 8/8); USER reports SPI_GETMOUSE `{6, 10, 1}` but no threshold doubling is applied
  anywhere. That is less acceleration than Windows 98, not more; it is not the cause and was not changed.

## Fix

- Kernel (`proc/lease_input.c`, `abi.h` `CIUKI_INPUT_LEASE_CURSOR_FD` = -4,
  `struct ciuki_input_lease_cursor`, flag `CIUKI_INPUT_LEASE_CURSOR_WARP`): the route's holder reads
  its position (GetCursorPos) or sets it (SetCursorPos) with `CIUKI_SYS_INPUT_READ` on the new pseudo
  descriptor; no new syscall number. The warp runs with interrupts off, the exclusion of the IRQ-time
  divert, so every motion after it starts from the new position; it is clamped as motion is (screen,
  route clip); the remainders stay. The unread MOTION code 0 records after the ring's last button or
  wheel record are superseded (they leave the ring) and one MOTION code 0 record at the new position is
  queued at the warp: Wine's merged WM_MOUSEMOVE moved to the tail with the new time, or its new one
  (set_cursor_pos). Raw code 1 records (DirectInput) stay, in order, with their stamps. (Round 1
  rewrote the superseded records in place; round 2 changed it, see below.) A WARP
  naming another window than the route's answers EAGAIN with the current one. The shown lease pointer
  follows the warp (`pointer_track_route`).
- USER (`sdk/win32/user32/input.c`): while this process holds the lease and the kernel answers,
  SetCursorPos sets the route's position (no desktop round trip: the desktop's copy is read back at the
  route's renewal or disarm, as for routed motion) and GetCursorPos returns the route's position, unread
  motion included. Otherwise the desktop path is unchanged, plus (`desktop.c u32_pointer_warp_event`)
  the newest pending input event, when it is a position, takes the new position, or a position event at
  it is queued behind the pending events (Wine's merged WM_MOUSEMOVE).
- StarCraft's COVER route and the desktop pointer: unchanged, except that a SetCursorPos while routed
  now moves the route (before, it moved only the desktop's unused copy) and that SetCursorPos on the
  desktop path now yields the WM_MOUSEMOVE that Wine generates and wa.exe's centre check expects.

## Trial record

Every 2 s of holder reads or cursor calls, and the route's totals at its disarm:

```
[input] lease cursor holder=46 window_ms=2000 warps=4 races=1 superseded=1 appended=1 refused=1 gets=3
  get_max_dx=0 get_max_dy=0 records=0 msg_max_dx=0 msg_max_dy=0 speed=8 motions=1
  accel=x0:0,lt1:0,x1:1,gt1:0,x2:0,x4:0
```

`warps` SetCursorPos calls applied to the route; `races` warps that found hardware motion queued since
the previous warp and `superseded` those records (the recentre races avoided); `appended` warps that
found no unread position record to supersede (every warp queues one record at its position);
`refused` window mismatches; `gets` GetCursorPos calls and
`get_max_dx/dy` the largest distance from the last warp they saw; `records` and `msg_max_dx/dy` the same
for the position records the game read (a recentring game's per-message delta); `accel` the multiplier
the route's ballistics gave each hardware motion of one axis: 0, below 1x (edge clamp, remainders),
1x, (1x,2x), [2x,4x), 4x and more. At speed 8 a healthy trial shows only `x1` (plus `lt1`/`x0` at the
screen edges) and `msg_max` of the order of one frame's hand motion. Host run of the WA loop (40 + 40 +
40 packets, then disarm):

```
[input] lease cursor holder=46 total_ms=0 warps=91 races=0 superseded=0 appended=91 refused=0 gets=0
  get_max_dx=0 get_max_dy=0 records=291 msg_max_dx=40 msg_max_dy=8 speed=8 motions=200
  accel=x0:0,lt1:0,x1:200,gt1:0,x2:0,x4:0
```

## Host evidence

- `tests/host/lease_input_test.c` (`test_wormsmouse`, production i8042 queue and route): the WA
  procedure on PS/2 packets. Legacy path (SetCursorPos not reaching the route, as before): camera 13805
  for 1680 counts of hand motion, 319 in one message. Fixed: the camera equals the hand motion exactly
  for steady, fast and burst movement, max 40 a message; the recentre race (motion between the read and
  SetCursorPos) is superseded, never counted twice (the legacy path overcounts); GetCursorPos includes
  unread motion; clamp, clip and scale; the merge stops at a press; raw deltas kept; window check;
  ENODEV/EINVAL; window and total records; histogram at speed 16 (2x) and the edge clamp. 3725 checks.
- `tests/host/win32/user32/wormsmouse_test.inc` (production USER, fixture route with the same
  contract): the WA procedure through PeekMessage/DispatchMessage; before (kernel answers ENODEV, the
  old path): camera 930 for 60 counts, max 60 a message, 30 DESK_V3_WARP; after: exact, max 40, no
  DESK_V3_WARP; raced moves superseded; Quake-style GetCursorPos/SetCursorPos loop exact without
  pumping; desktop path: a move held behind SetCursorPos takes the new position, SetCursorPos queues one
  WM_MOUSEMOVE. Against HEAD's user32 (input.c, desktop.c, internal.h) the same test fails at
  `wormsmouse_test.inc:118` (SetCursorPos never reaches the route).

## Round 2 (2026-11-24 21:20): merge with fx-sclat

Lead decisions on round 1: no DESK_V3_WARP while routed (accepted); SetCursorPos generates WM_MOUSEMOVE
on both paths (accepted); Windows 98 MouseThreshold1/2 + MouseSpeed ballistics deferred to the owner
(not implemented, pointer feel unchanged); pseudo descriptor on `CIUKI_SYS_INPUT_READ` (accepted).

Integration brought fx-sclat (0ed219afc): each routed record's queue-to-read latency is split at the
program's first message call that could have taken it (`asked_at`, a prefix of the ring in queueing
order; `lease_input_message_call` from the Win32 PeekMessage yield, SELECT and message waits).
Conflicts in `proc/lease_input.c`, `ciuki/lease_input.h` and `tests/host/lease_input_test.c` were
resolved keeping both: both comment blocks, both ring fields, both helper sets, both disarm records
(`route-split`, keys, `cursor` in that order), both tests.

The warp needed one semantic change for the split. Round 1 rewrote the superseded position records in
place, so each kept its hardware queueing stamp (and its `asked_at`) and was read as if it had waited
since then. Host proof on the production route (`test_wormsmouse_sclat`, built against that naive
resolution): a motion queued at t0, passed by two message calls, superseded by SetCursorPos(centre) at
t0 + 150 ms and read at t0 + 151 ms was recorded as `max_us=151000 reading_max_us=151000
ours_max_us=149000 ours_over4=1`: a 1 ms read counted as 151 ms late, 149 ms of it "ours". Restamping
in place is no fix: on a relative route the raw records between the superseded ones keep their older
stamps, so `queued_at` would leave queueing order, which `mark_asked` relies on. The warp now does
what Wine's `merge_mousemove` does (Wine 10.0 `server/queue.c`: the backward search skips WM_INPUT
messages, stops at the first other message, which must be a WM_MOUSEMOVE of the same window not being
processed; then `prev->time = msg->time;`, `list_remove( ptr ); list_add_tail( &input->msg_list,
ptr );`; `set_cursor_pos` queues its WM_MOUSEMOVE with `always_queue` 1, merged or appended by
`queue_hardware_message`): the superseded position records leave the ring, the raw records close
up in order with their stamps and asked marks (the asked count drops by the superseded asked
records), and one position record is queued at the warp through `push`, which asks for it at once
while a thread of the holder waits for messages, as for any record. A superseded record is never read
and never enters the latency record; the warp's record measures from the warp. Program-visible
behaviour is unchanged: USER posts one WM_MOUSEMOVE per position record and the Win32 queue already
merged the identical moves the in-place rewrite produced.

One fx-sclat check assumed its split line is the last kernel line of the 2 s read; that read also
logs the `[input] lease cursor` window record (motions are counted on every route), after the split.
The check now asserts what its comment says: the split line comes right after the latency line
(`test_log_next`).

Host evidence (`tests/host/lease_input_test.c`, 6971 checks, 0 failures; naive resolution: 12
failures): `test_wormsmouse_sclat` covers (1) the race above: one record read, `max_us` 1000, no ours;
(2) a relative route: four records of a packet passed by two calls, one more packet, then a warp:
the three positions leave, the three raw records stay in order with stamps t1, t1, t1 + 3 and two
asked marks, `asked_prefix_ok`; the raw records are counted with their real wait (51 ms, 49 ms of it
ours) and the warp's record with 1 ms; (3) another thread waiting in GetMessage: the warp's record is
asked at the warp and wakes the readers; superseded while asked, its prefix slot goes with it; the
route's `route-split` and `cursor` totals at the disarm are exact. Round 1's tests pass unchanged
(their counters keep their meaning).

## Round 3 (2026-11-24 22:05): Codex design-conformance review findings

The lead's directive closes the four findings of `build/codex/review-wormsmouse-1.md`. Each fix has a
host test that fails on round 2's code (integration 4000abc3d) and passes after it.

1. **An exhausted EAGAIN no longer falls back to the desktop** (`sdk/win32/user32/input.c`
   SetCursorPos). `lease_cursor` makes two attempts. If the route moved to another window under both
   (EAGAIN twice), or refused the record (EFAULT, EINVAL), the old code sent `DESK_V3_WARP` and
   returned TRUE, but the route's position did not move. That is the round-1 defect, reported as
   success. Now only "no route" falls back to the desktop: ENODEV (no lease, or not the holder),
   EBADF (a kernel without the pseudo descriptor) and ENOSYS (an SDK without it). Every other error
   fails with `ERROR_ACCESS_DENIED` (5), the error this function already sets when there is no
   foreground window.

   Wine 10.0's `NtUserSetCursorPos` (`dlls/win32u/input.c:707`) returns FALSE when the server
   request fails. It uses `wine_server_call`, so it sets no last error itself. The value 5 is this
   project's choice; see the report's decisions.

   Test: `wormsmouse_test.inc` section 6. Before the fix it failed at line 269
   (`SetCursorPos=1 error=0 DESK_V3_WARP sent=1`).
2. **The warp's receiver is resolved before any merge** (`desktop.c` `u32_pointer_warp_event`,
   `input.c` `u32_pointer_recipient`). Wine 10.0 `server/queue.c` `queue_hardware_message` (line
   1891) calls `find_hardware_message_window` (line 1816) first. That uses the foreground input's
   capture, or `shallow_window_from_point` and `window_thread_from_point`. It then takes
   `input = thread->queue->input` and only then calls `merge_message` → `merge_mousemove` (line 803)
   on that queue. The new `u32_pointer_recipient` returns the capture's root, or this process's
   top-level window on top at the point. Like the server's search, it is shallow and sends no
   WM_NCHITTEST from inside SetCursorPos. A disabled window counts, because the desktop sends this
   process the moves over it.

   Whether another process's window is on top is decided as `WindowFromPoint` decides it:

   - the foreground window or a full-screen lease wins at once;
   - otherwise `foreign_covers` consults the window server, then `DESK_V3_WINDOW_AT`. That desktop
     request is factored out of `WindowFromPoint` as `desktop_window_at`, unchanged.

   If another process's window is on top, or no window of this process is at the point, nothing is
   merged or queued here.

   Delivering a held move as sent exposed a stale GetCursorPos: dispatching that older move set
   USER's pointer back to its position. Wine's `get_cursor_pos` (`win32u/input.c:735`) reads the
   desktop's current cursor (`desktop_shm->cursor`), not the last message's position. So the warp
   now marks the DESK_MOTION events pending in this process's threads (`U32_MOTION_BEFORE_WARP`, a
   USER-private bit in the decoded packet's `flags`, which is not decoded for input packets). Their
   dispatch delivers the move as sent and leaves `u32_pointer` at the warp's position. A merged move
   loses the mark, since it is the warp's move.

   Tests: `wormsmouse_test.inc` section 7 (no window of this process at the point, no capture) and
   `wormsmouse_foreign_test.inc` (another process's window, from the fx-xprocwin fixture, covers this
   process's window at the point; the desktop names it; then the desktop names this process's window
   and the move is merged). Before the fix, the held move was rewritten to the warp's point and
   delivered here outside the window: section 7 failed at line 316 (`lParam 012c0190`, that is
   (400,300)), and the foreign test at line 42 (`lParam 00960096`, that is (150,150)). Without the
   mark, section 7 failed at line 317 (GetCursorPos returned the held (50,60), not (400,300)).
3. **A merged warp takes the warp's time.** `merge_mousemove` sets `prev->time = msg->time`, and
   `set_cursor_pos` (line 567) stamps its message with `get_tick_count()` through
   `alloc_hardware_message`. The merged event's `monotonic_ns` is now set to the same tick as the
   append path's, so MSG.time and GetMessageTime describe the warp.

   Test: `wormsmouse_test.inc` section 8. Before the fix it failed at line 333 (time 88401, the
   held move's; the warp was at 88441).
4. **Cursor-delivery statistics are counted only after a successful copy**
   (`src/kernel/proc/lease_input.c` `read_records`). A position record's `records` and
   `msg_max_dx/dy` used to be counted at dequeue. A failed `copy_to_user` pushed the record back
   without undoing them: a retry counted it twice, and a warp that then superseded it left a maximum
   for a position the program never read.

   Now the dequeue notes the record and the warp in force at that moment, and the counting happens
   with the latency accounting, after the copy.

   Test: `lease_input_test.c` `test_wormsmouse_copy_stats`. Before the fix: 5 failures, including
   `records=2 msg_max_dx=40` after a failed copy, and a final record of `records=6 msg_max_dx=40`
   (after the fix: `records=4 msg_max_dx=3 msg_max_dy=2`).

None of this changes the ABI: no new constant, record, syscall or message. `U32_MOTION_BEFORE_WARP`
is private to USER (`sdk/win32/user32/internal.h`). Program-visible behaviour on the routed path,
which Worms Armageddon gameplay uses, changes only when a warp cannot reach the route: SetCursorPos
now returns FALSE where it used to return TRUE.

## Round 4 (2026-11-24 22:46): closure review findings

The lead's directive closes every finding of `build/codex/review-wormsmouse-2.md` (worktree at
integration 3638b9788, which also carries fx-hlperf's POINTER dedupe in `input.c`/`desktop.c`, kept).
Each fix has a host test that fails on round 3's USER (`git show HEAD:` of `input.c`, `desktop.c`,
`internal.h`) and passes after it. All changes are in USER (`sdk/win32/user32`); the kernel is not
touched this round.

1. **The desktop decides the warp's receiver whenever another process's window covers the point**
   (`input.c` `u32_pointer_recipient`). Round 3 returned this process's window at once when it was the
   foreground window or when the process held a full-screen lease, and it treated a desktop answer of
   HWND 0 as "no answer", falling back to the local window. Wine 10.0 `server/queue.c`
   `queue_hardware_message` (line 1891) takes the foreground input when the message names no window
   (line 1935), calls `find_hardware_message_window` (line 1937; capture, else
   `shallow_window_from_point` over every process's windows) and frees the message when no window or
   thread is found (line 1939). Now, after the shallow local search:
   - no window of this process at the point: no receiver (unchanged);
   - no other process's visible window there (`foreign_covers`, the window server's tree, cached
     250 ms per point): this process's window on top (unchanged);
   - otherwise `DESK_V3_WINDOW_AT` decides, also over the foreground window and under a lease. Its
     answer 0 (the shell, the taskbar or a window without a Win32 identity, `apps/desktop/protocol.h`
     DESK_V3_WINDOW_AT) or another process's window means no receiver here; only a window of this
     process it names receives the move.

   `WindowFromPoint` keeps its foreground and lease shortcuts (fx-xprocwin, fx-wormsmatch): it answers
   what is drawn, while the warp's receiver must be the window the desktop delivers the next move to.

   Tests: `wormsmouse_foreign_test.inc` `test_wormsmouse_round4` section 1 (a foreign `WS_EX_TOPMOST`
   window over the foreground window; the same under a lease without a kernel route; the desktop
   naming this process's window still merges; the desktop's answer 0 over a non-foreground window).
   On round 3's USER: no desktop question and the held move merged (`0 desktop questions, 1 moves,
   first lParam 00320032`); the lease case failed the same way; answer 0 merged (`lParam 00960096`).
2. **DESK_V3_WINDOW_AT answers are matched by request token** (`input.c` `u32_window_at_answer`,
   `desktop_window_at`). The desktop answers with the request's token before its RESULT
   (`apps/desktop/client.c:7425`, `desk_v3_message(&answer, DESK_V3_WINDOW_AT, 12, p.request, 0, 0)`).
   USER kept one process-wide answer, reset at the start of each query; the wait releases USER
   (`desktop.c` `u32_wire_token` pauses under `u32_suspend`), so another thread's query, or a late
   answer to a query that had given up after two seconds, could be taken for this caller's point.
   Each query now links a record on its own stack (token, answered, HWND) before the wait
   (`u32_wire_token` stores the token right after the request is sent, before it pumps); whichever
   thread reads the answer stores it in the record with that token; an answer no record waits for is
   dropped. `WindowFromPoint` uses the same helper and is fixed with it.

   Tests: `test_wormsmouse_window_at` (thread 0 asks at P1, the fixture holds the answer, thread 1 asks
   at P2 from the wait and reads both answers; then a query that times out and whose answer arrives
   after the next query's RESULT in the same channel read). On round 3's USER: `thread 0 at P1 got F2`,
   and `a late answer to P1 taken for P2 (F1)`.
3. **No window-table pointer is kept across the desktop's wait** (`u32_pointer_recipient`). The handle,
   wire id and generation of the local candidate are kept instead; after an unanswered query the
   window is looked up again by handle and must still be a live top-level window with the same wire id
   and generation. Handles are never reused (w32srv `wr_new_id`, `apps/w32srv/directory.c:202`, a
   monotonic id), so a destroyed window cannot be mistaken for the one that took its slot; a window the
   desktop names is resolved after the wait as well.

   Test: `test_wormsmouse_round4` section 2: a window R of the process's second thread is on top
   locally where another process's window lies; the desktop does not answer; during the wait R is
   destroyed and R2 takes its table slot. On round 3's USER the warp's move was queued for R2
   (`the warp's move went to the window that took the slot (1 queued)`).
4. **Message coordinates are kept apart from the cursor** (`input.c` `u32_input_at`/`input_event`,
   `desktop.c` `event_dispatch_desktop`). Round 3 saved `u32_pointer`, dispatched the held move (which
   published its old position and ran application callbacks: WM_NCHITTEST in the hit test, the
   WH_MOUSE hook) and restored it: a callback read a stale GetCursorPos and a SetCursorPos made there
   was undone. Wine stamps every hardware message with the cursor when it is queued
   (`queue_hardware_message`, `msg->x = desktop_shm->cursor.x`, line 1927); `peek_message` gives MSG.pt
   and GetMessagePos that stamp (`win32u/message.c` lines 2798, 2941, 3004); `process_mouse_message`
   hit-tests `msg->pt` (line 2470); `get_cursor_pos` reads the desktop's current cursor
   (`win32u/input.c` line 748). Now a packet marked as sent before a SetCursorPos still in force is
   dispatched with its own position (a move's point, a button's or wheel's the point stamped at the
   warp) and never writes `u32_pointer`; nothing is saved or restored. Every mouse message's MSG.pt is
   its own position (before, a callback's SetCursorPos changed it); a key message's stays the cursor.

   The warp now marks every pending input packet (`U32_INPUT_BEFORE_WARP`, renamed from
   `U32_MOTION_BEFORE_WARP`) and stamps each pending button and wheel packet with the position the
   pointer had when the desktop sent it: per thread, the cursor before the call (`from`) and then each
   pending move's point in order (`desktop.c` `warp_mark`). The stamp goes in the decoded packet's
   `x`, `y`, which are not decoded for input packets (`apps/desktop/protocol.c` clears the decoded
   packet and fills only the header fields and `event` for them).

   Test: `test_wormsmouse_round4` section 3 (a held move and a held button down, another process's
   window receives the warp, the WM_NCHITTEST callback reads GetCursorPos and calls SetCursorPos). On
   round 3's USER: `callback GetCursorPos 30,40, after 150,150; 1 button(s) at lParam 00960096`
   (expected 150,150 in the callback, 155,155 after, the button at 30,40).
5. **Also found this round: input read while the receiver is resolved.** The `DESK_V3_WINDOW_AT` wait
   pumps the channel after the warp's RESULT, so a move the desktop sent after the warp can be queued
   behind the held ones (or replace the held tail move, win16fix coalescing) before the merge. Round 3
   merged the warp into the newest pending input event, that newer move, and the hand's motion after
   the warp was lost. Now the merge or insertion considers only the packets marked at the call: the
   warp's move is merged into the last marked input packet when it is a move, else inserted right
   after it (or before the first unmarked input packet), as Wine queues the `set_cursor_pos` message
   at once and later input behind it.

   Test: `test_wormsmouse_round4` section 4. On round 3's USER the program received one move at the
   warp's point (`lParam 00960096`) instead of the later move (60,70), and GetCursorPos stayed 150,150.

No ABI change: no new constant, record, syscall, devctl or desktop message; `docs/developer-api.md` is
byte-identical after regeneration. `U32_INPUT_BEFORE_WARP` and `u32_input_at` are private to USER.
The routed path that Worms Armageddon gameplay uses (`lease_cursor`) is unchanged.

## Round 5 (2026-11-24 23:46): second closure review findings

The lead's directive closes every finding of `build/codex/review-wormsmouse-3.md` (worktree at
integration 81d3c0608, round 4 merged). Each fix has a host test that fails on round 4's USER
(`git show HEAD:` of `input.c`, `desktop.c`, `internal.h`) and passes after it. All changes are in USER
(`sdk/win32/user32`); the kernel, the desktop and the protocol are not touched.

1. **Finding P1: no waiting record on a thread's stack** (`desktop.c` `struct request`,
   `u32_wire_token`, `u32_desktop_cleanup`; `input.c` `struct window_at_wait`, `window_at_open`,
   `window_at_close`, `u32_window_at_cleanup`). Round 4 linked a stack-local `window_at_wait` in a
   process-wide list, and `u32_wire_token` (which every `DESK_V3_WINDOW_AT` query goes through) had
   always linked its stack-local `struct request` in another. A thread terminated during the wait
   (TerminateThread; ExitThread from a procedure the wait pumped) never unlinks either, and its stack
   belongs to the kernel once the thread is reaped. `u32_desktop_cleanup` removed the request records
   by reading them, and a late answer or RESULT walked both lists: on the reclaimed stack, a fault; on
   a reused one, a write into another frame. fx-exitq3b set the rule for this class: no cleanup path
   reads a thread's stack (its send frames moved to the USER heap for the same reason). Both records
   are now USER heap blocks that carry the waiting thread's ID: allocated before the request is sent
   (only for requests that wait; an allocation failure sends nothing and fails with
   ERROR_NOT_ENOUGH_MEMORY), unlinked and freed on every return, and freed by the thread cleanup
   (`cleanup_thread` → `u32_desktop_cleanup(tid)` → `u32_window_at_cleanup(tid)`; TID 0 at the
   FreeLibrary detach frees all) reading only the heap. Microsoft Learn, TerminateThread: the target
   thread's initial stack is freed (only Windows Server 2003 and XP leak it); DllMain: a terminating
   process's DLLs must not clean up (unchanged, `UserDllMain`).

   Same class elsewhere (audit, not changed: outside the finding's path): `system_clipboard.c` links a
   stack-local `struct clip_rpc` in its `pending` list and no thread cleanup removes it.

   Test: `test_wormsmouse_round5` section 4 (`wmo_victim`): modelled thread 4 runs on a ucontext stack,
   parks inside the wait of `WindowFromPoint` and of `SetCursorPos` (the desktop's answer held), its
   stack is made `PROT_NONE`, `w32_user_thread_cleanup` runs, the late answer and RESULT arrive, and the
   process queries again. On round 4's USER: AddressSanitizer SEGV in `u32_desktop_cleanup`
   (`desktop.c:28`, reading the victim's stack `struct request`) called from `cleanup_thread`.
2. **Finding 2: the warp takes effect in the desktop's order** (`input.c` `desktop_warp`,
   `u32_warp_result`; `desktop.c` `event_dispatch_desktop` RESULT branch, `u32_pointer_warp_event`).
   Round 4 set the cursor and queued the warp's move after `u32_wire_token` returned, and then resolved
   the receiver with a second wait (`DESK_V3_WINDOW_AT`). Both waits release USER: the receiving thread
   could dispatch a move the desktop sent after the warp, and another SetCursorPos could take effect;
   the older warp then moved the cursor back and queued its move after newer input. One shared "before
   warp" mark could not tell which warp marked a packet.

   Wine 10.0 runs the whole warp inside one server request: `DECL_HANDLER(set_cursor)`
   (`server/queue.c` line 3983) calls `set_cursor_pos` (line 4023 → 567), which allocates the
   WM_MOUSEMOVE and calls `queue_hardware_message` (line 1891): the cursor moves
   (`update_desktop_cursor_pos`, line 1917), the receiving thread is found over every process's windows
   (`find_hardware_message_window`, line 1937), the message is freed when there is none (1942) or merged
   or queued there (1950), before any later input. The Windows 98 Resource Kit describes the same single
   ordering point: "the interrupt handler converts these interrupts to messages and sends the messages
   to a raw input thread area, which in turn passes each message to the appropriate message queue"
   (chapter 28 "Windows 98 Architecture", section "Core System Components", `build/rskt/wrkc28_8.htm`). Here the desktop owns the cursor and the
   stacking, and its channel is that order. `SetCursorPos` on the desktop's path now:
   - opens a heap record with the point, sends `DESK_V3_WINDOW_AT` for it without waiting
     (`u32_wire_ahead`), then the `DESK_V3_WARP` (`u32_wire_token`, which stores the WARP's token in the
     record before it pumps). The desktop answers a connection's requests in order, so the window-at
     answer reaches the record before the WARP's RESULT;
   - the warp takes effect where that RESULT is read, by whichever thread pumps it
     (`event_dispatch_desktop` → `u32_warp_result`): FROM is the cursor at that point, the cursor
     becomes the point, the pending input packets are marked and stamped (`warp_mark`), and the move
     is merged or queued in the receiver's thread (`u32_pointer_warp_event`). No wait separates the
     RESULT from the merge: every packet read before it was sent before the warp, every packet read
     after it is newer. Two overlapping SetCursorPos calls take effect in the order the desktop applied
     them, and the shared mark is again exact: a marked packet was sent before a warp already applied.
     A refused WARP (RESULT error) changes nothing and SetCursorPos fails as before.
   This also closes the round-1 open point: a move the same channel read drained right after the
   WARP's RESULT used to count as sent before the warp and was merged into the warp's move.

   Tests: `test_wormsmouse_round5` section 1, with a fixture knob `desk_stall_op` that holds the
   desktop's answers from one request on and releases them in order: (a) thread 1 owns the receiver;
   during thread 0's wait it reads the WARP's RESULT and a move Q (130,310) the desktop sent after it
   and dispatches both; (b) thread 1 calls SetCursorPos(120,320) while thread 0 waits for its own
   (100,300). On round 4's USER: `cursor 100,300, 2 moves, last lParam 00500064` for (a) (the warp's
   move dispatched after Q) and `cursor 100,300` for (b) (the older warp applied last). Also
   `test_wormsmouse_round4` section 4 (the move after the warp now arrives right after the WARP's
   RESULT): on round 4's USER `1 moves, last lParam 00960096` and GetCursorPos 150,150.
3. **Partial receiver item: the desktop names every warp's receiver** (`input.c` `u32_warp_result`).
   Round 4 asked the desktop only when the window server's tree showed another process's window at the
   point (`foreign_covers`), kept that answer 250 ms per point, and could not see native windows. Now
   every desktop-path warp carries the desktop's answer, read at the RESULT: this process's window
   named → its top-level window receives the move (looked up by handle at that moment; handles are
   never reused, `wr_new_id`); another process's window or 0 → nobody here; the capture's window when
   this process holds the capture (Wine: the foreground input's capture, line 1816). Only a desktop
   that gave no answer leaves this process's own top window (`u32_pointer_top`, the shallow search of
   rounds 3-4). The round-4 lookup by handle, wire id and generation after the wait is gone with the
   wait.

   **Native covering windows.** A native window is a desktop client without a Win32 identity: the
   desktop's own windows, the shell areas and native CiukiOS programs (Files and the like). The window
   server never lists them, so `foreign_covers` cannot see them; the desktop's `DESK_V3_WINDOW_AT`
   hit test covers every client (`apps/desktop/input.c` `desk_win32_window_at`) and answers HWND 0 when
   the topmost one at the point has no Win32 identity (`apps/desktop/client.c:7421-7428`,
   `hit->v3_win32_hwnd`). Windows 98 has no window outside USER: every window there is a USER window
   that the raw input thread can choose. A native window here is a window of no Win32 thread, so the
   warp's move goes to no Win32 window, exactly what answer 0 now means. The cost is one more request
   per desktop-path SetCursorPos (sent ahead, no wait of its own); Worms Armageddon gameplay uses the
   kernel route (`lease_cursor`), which never takes this path.

   Tests: `test_wormsmouse_round5` section 2: (a) WindowFromPoint finds nothing of another process at
   a point, another process's window is shown there 10 ms later and the desktop names it; (b) no Win32
   window of another process at the point and the desktop answers 0 (a native window). On round 4's
   USER: `0 desktop questions, 1 moves, first lParam 003c00c8` and `0 desktop questions, 1 moves, first
   lParam 00960032` (this process's held move rewritten to the warp's point in both).
4. **Finding 3: WindowFromPoint uses the desktop's answer** (`input.c` `WindowFromPoint`,
   `point_within`, `foreign_covers`). Round 4 used the answer only when it named another process's
   window; HWND 0 or this process's window fell back to the `local` result found before the wait, which
   another thread could destroy meanwhile, and a point over the foreground window was answered locally
   even under another process's topmost window. Microsoft Learn, WindowFromPoint: the return value is
   "a handle to the window that contains the point", NULL when no window exists there. Now: answer 0 →
   NULL (no Win32 window contains the point); this process's window → that window's child at the point,
   looked up after the wait (`point_within`); another process's window → its child from the window
   server (unchanged); no answer → the local search made again after the wait. Over the foreground
   window only another process's `WS_EX_TOPMOST` window makes the desktop be asked: the foreground
   window is above every other non-topmost window (the desktop places new windows below it), so a
   window of another process that is not topmost behind it still costs no desktop question
   (`foreign_covers(p, topmost)`, one tree read gives both answers). The fx-wormsmatch lease shortcut
   stays (a leased screen shows only this process's windows).

   Tests: `test_wormsmouse_round5` section 3. On round 4's USER: `WindowFromPoint with the desktop's
   answer 0: Under (this process's window behind)`, `the local window destroyed during the wait: the
   destroyed L1`, `under another process's topmost window over the foreground window: the foreground
   window, 0 desktop questions`. The window of another process behind the foreground window asks no
   question in both.

Fixture changes (`tests/host/win32/user32/user32_test.c`): the fake desktop's default
`DESK_V3_WINDOW_AT` answer is this process's top window at the point (`u32_pointer_top`), as the real
desktop names it, instead of 0; `window_at_zero` asks for the answer 0; `desk_stall_op` holds what the
desktop sends from the next request with that opcode on, `desk_stall_release` delivers it in order.
`test_wormsmouse_round4` sections 1, 2 and 4 are adapted to the new order (section 1's answer 0 uses
`window_at_zero`; section 2 stalls the WARP instead of the WINDOW_AT, since the WARP's wait is now the
only one; section 4's later move follows the WARP's RESULT).

No ABI change: no new constant, record, syscall, devctl or desktop message; `docs/developer-api.md` is
byte-identical after regeneration. The desktop already answers `DESK_V3_WINDOW_AT` with the request's
token before its RESULT; this round only sends one ahead of each desktop-path WARP.

## Round 6 (2026-11-25 00:40): third closure review findings

The lead's directive closes the findings of `build/codex/review-wormsmouse-4.md` (worktree at integration
16abb7aef, round 5 merged). Each fix has a host test that fails on round 5's code (`git show HEAD:` of
`sdk/win32/user32/{input.c,desktop.c,internal.h}` for USER, of `apps/desktop/client.c` for the desktop) and passes
after it. This round touches USER and the desktop. The protocol gains one reply and no opcode. The kernel is not
touched.

1. **Finding 1: the receiver is chosen in the warp's own turn** (`apps/desktop/client.c` `window_at_answer`,
   DESK_V3_WARP case; `sdk/win32/user32/input.c` `desktop_warp`, `u32_window_at_answer`). Round 5 sent a
   `DESK_V3_WINDOW_AT` for the point ahead of each desktop-path `DESK_V3_WARP`. `desk_receive_turn`
   (`client.c`) reads at most 16 packets of a connection per turn, so the two requests could be taken in
   different turns. If another program showed a window at the point in between, USER applied the earlier answer
   to the later warp and queued the move for the window that had been there. Wine 10.0 does the whole warp in one
   server request: `DECL_HANDLER(set_cursor)` (`server/queue.c` line 3983) → `set_cursor_pos` (567) →
   `queue_hardware_message` (1891) → `find_hardware_message_window` (1937), with the cursor already moved.

   The desktop now answers an accepted WARP itself. In the same `desk_v3_receive` call that sets `mouse_x/y`, it
   queues the existing `DESK_V3_WINDOW_AT` answer record (12 bytes: HWND, process, 0; window 0, generation 0)
   with the WARP's token, ahead of the WARP's RESULT. The answer names the window at the pointer's new position,
   after the desktop's own clamping (clip rectangle, leased screen). This is the minimal protocol change the
   directive allows: an optional reply in an existing format, no new opcode, no new field.
   - A refused WARP (`-EPERM`: not the focus program's, minimised, session gate) gets no answer.
   - The answer is queued only for a request (token non-zero), as the client parser requires.
   - Other WARP senders ignore it: `src/probes/desktop_v3/peer.c` reads only RESULT errors, LEASE_EVENT and
     PING, and an older USER drops a WINDOW_AT answer whose token no record holds.

   USER sends only the WARP and matches the answer by the WARP's token (`w->warp`). `u32_wire_ahead` is gone.
   `protocol.h` documents the reply at WARP and at DESK_V3_WINDOW_AT, and `docs/developer-api.md` is
   regenerated with those two comment changes.

   Tests:
   - Desktop: `tests/host/desktop/v3_test.c` `wormsmouse_round6` (production desktop).
     - A WARP over the program's own window: WINDOW_AT answer `0x100`, process 42, before the RESULT.
     - Another program's topmost window shown over the point after a WINDOW_AT that named the program's own
       window: the next WARP names it (`0x300`, process 44).
     - A WARP clamped to 799,599, off every window: answer 0.
     - A refused WARP (another program's window while it is not the focus): `-EPERM` and no answer.
     - Round 5's desktop fails the first assertion (no answer for the WARP).
   - USER: `test_wormsmouse_round6` section 1.
     - Setup: the desktop's answer for the point is this process's window Under until another program shows
       Late there, just before the desktop takes the WARP (`wmo6_scene_hook` on the WARP's send).
     - Round 5's USER: one separate WINDOW_AT, first lParam `003c00c8`. The move held from before the warp
       was rewritten to the warp's point for Under.
     - Now: no separate WINDOW_AT, one WARP answer, the held move as sent (`30,40`).
   - The fixture's fake desktop (`user32_test.c` `fixture_window_at`) answers every accepted WARP as the real
     desktop now does. `warp_answers` counts those answers. The warp checks of rounds 3-5 now count the WARP's
     own answer instead of a separate WINDOW_AT.
2. **Directive item 2: WindowFromPoint keeps no answer; native coverage** (`input.c` `foreign_covers`,
   `WindowFromPoint`).
   - The 250 ms per-point reuse of the window server's tree is removed: the tree is read at every call. Round 5
     could miss, for 250 ms, a window another process showed at the point: a topmost one over the foreground
     window, or any window over no window of this process. Windows 98's USER keeps every window in one list
     ("The User component manages ... output to the user interface (windows, icons, menus, and so on)",
     Resource Kit chapter 28, "Core System Components", `wrkc28_8.htm`). Wine 10.0 lists the windows at the
     point from the server at each call (`dlls/win32u/window.c` `window_from_point`, line 2572).
     Invalidating the reuse instead, on every show or z-order change this process learns of, was not possible:
     the desktop tells a process nothing when another program's window is shown or restacked, and the window
     server sends no change notices.
   - Native coverage. A native window is a desktop client without a Win32 identity: the shell's areas, Files,
     any native program. It is in no window-server record, so the tree can never rule it out. The desktop
     orders every client, so the rule is now:
     - over this process's window that is neither the foreground window nor `WS_EX_TOPMOST`, another
       program's window or a native window can lie above it: the desktop is asked at every call (no tree
       read);
     - over the foreground window or a topmost window of this process, only a topmost window can lie above it:
       the tree is read, and the desktop is asked when another process's topmost window covers the point (as
       in round 5);
     - over no window of this process, the desktop is asked only when another process's window covers the
       point. A native window there means no window either way: the desktop answers 0, and NULL is the right
       result.

     The remaining gap is a native topmost window over the foreground window or over a topmost window of this
     process: a native window the user set "Always on top" (`DESK_NATIVE_TOPMOST`, `shell.c` system menu), or
     the taskbar under a window that extends over it. Covering it would need a desktop question on every call
     over the foreground window, the fx-xprocwin round 2 census regression (Delphi `TApplication.Idle`).
   - Tests: `test_wormsmouse_round6` section 2.
     - (a) A topmost window of another process shown 10 ms after a query over the foreground window.
     - (b) Another process's window shown 10 ms after a query over no window.
     - (c) A native window (answer 0) over this process's window below the foreground window, with no Win32
       window of another process there.
     - Round 5's USER: (a) "the foreground window, 0 desktop questions", (b) NULL, (c) "Under, 0 desktop
       questions". Now: the topmost window, the window, NULL (one desktop question each).

   **Cost (host, production USER fixture, ASan/UBSan `-O1`, 2000 calls each, `wmo6_cost`):**

   | WindowFromPoint at | round 5 (250 ms reuse) | round 6 |
   |---|---|---|
   | the foreground window, no other process's window there | 1 w32srv request in 2000 calls, 1.42 µs/call | 2000 w32srv requests (one tree page each), 0 desktop questions, 16.5-17.1 µs/call |
   | this process's window below the foreground window | 1 w32srv request, 0 questions, 1.45 µs/call | 0 w32srv requests, 2000 desktop questions, 12.6-12.9 µs/call |
   | no window | 1 w32srv request, 0.56 µs/call | 2000 w32srv requests, 0 questions, 15.4-15.7 µs/call |

   The fixture's desktop and w32srv answer at once, so these figures are USER's own cost per call. On the T23,
   each call adds a synchronous round trip: to w32srv (`W32R_WINDOW_CHILDREN`, one page) or to the desktop (one
   desktop turn). This round does not measure that round trip on hardware.
   - Callers that repeat the call: Delphi's idle (one call per message batch, normally over the foreground
     window: one w32srv request each), TrackMouseEvent's 50 ms timer (`upper.c` `track_tick`: 20 calls a
     second while tracking) and SendInput's mouse injection (`inject.c`).
   - A leased full-screen program is answered locally, as before (fx-wormsmatch), and so is a program without
     a desktop connection.
3. **Finding 2 of review 4: a window of this process that the desktop names gets the local search's checks**
   (`input.c` `WindowFromPoint`; round 5's `point_within` removed).
   - Round 5 returned the named top-level window, checking only that it existed, was top-level and was not
     being destroyed. A disabled window, or one answering `HTTRANSPARENT`, came back even though the local
     search had passed over it.
   - Now, when the desktop names a window of this process (or gives no answer), the local search runs again
     after the wait, with all its checks: hidden and disabled windows are not candidates (Microsoft Learn,
     WindowFromPoint: "does not retrieve a handle to a hidden or disabled window"), and `HTTRANSPARENT` passes
     to the window below (Wine 10.0 `dlls/win32u/window.c` `window_from_point`, lines 2606-2611: "continue
     search with next window in z-order").
   - Wine differs on disabled top-level windows. Its server skips only a disabled child
     (`server/window.c` `is_point_in_window`, lines 893-895), and `window_from_point` returns a disabled
     window with `HTERROR` (lines 2592-2597). USER keeps the documented rule it has applied since fx-mdi.
   - Remaining gap: when the named window is passed over, the result is this process's next window at the point.
     Another process's window could lie between the two, and only the desktop knows that order.
   - Tests: `test_wormsmouse_round6` section 3 (the desktop names D, disabled, or T, `HTTRANSPARENT`, over
     Under, with another process's window at the point). Round 5's USER: "the disabled window", "the
     transparent window". Now: Under for both.
4. **Finding 3 of review 4: a warp whose thread ended still takes effect** (`input.c`
   `u32_window_at_cleanup`, `u32_warp_result`, `struct window_at_wait.orphan`).
   - Round 5 freed the record when its thread was cleaned up. The warp's later successful RESULT then found
     nothing: the cursor kept its old position and no move was queued for the surviving receiver.
   - Now the thread cleanup keeps a record whose WARP RESULT has not been read and marks it orphaned. The RESULT
     applies it like any other (cursor, marks, move for the receiver's thread) and frees it.
   - Wine's `set_cursor` completes in the server whatever happens to the caller. The cleanup reads only the
     heap record (fx-exitq3b). The process detach (TID 0) frees every record. At most one orphaned record per
     terminated thread waits for a RESULT that never comes (desktop gone) until the process detaches.
   - Tests:
     - `test_wormsmouse_round6` section 4: thread 4 is terminated in SetCursorPos(60,60)'s wait, its stack is
       reclaimed, and the cleanup runs before the late RESULT. Round 5's USER: "cursor 50,150, 0 moves". Now:
       cursor 60,60, and Under (thread 0) receives the move at 60,60.
     - Round 5 section 4 now expects the cursor at 60,60.
5. **Finding 4 of review 4: no request record leaks in a lease's retry sleep** (`desktop.c` `u32_wire_token`).
   - Round 5 unlinked the request record and kept it allocated across the unlocked retry sleep. A thread
     terminated there left it where the cleanup could not find it.
   - Now every attempt allocates its own record, and the retry frees it before the sleep.
   - Test: `test_wormsmouse_round6` section 5. Thread 4 asks for a lease, gets a transient `-ETIMEDOUT` (-110),
     and is parked in the retry sleep and terminated. The fixture counts live heap blocks
     (`allocations`). Round 5's USER: "1 USER heap block(s) left", and the fixture's final `!allocations`
     teardown check fails too. Now: none.

ABI and protocol: no new constant, record, syscall, devctl or desktop opcode. `scripts/test/host_kernel_tests.sh
--abi`: 4982 layout checks, 124 devctl commands, 127 desk opcodes distinct (unchanged). The desktop's reply to an
accepted WARP is the existing `DESK_V3_WINDOW_AT` server record.

## Round 7 (2026-11-25 01:23): fourth closure review, WindowFromPoint

The lead's directive closes the remaining finding of `build/codex/review-wormsmouse-5.md` (worktree at
integration 1287ab966, round 6 merged as 349fd3c14). Each case has a host test that fails on round 6's code
(`git show HEAD:` of `sdk/win32/user32/input.c` for USER; of `apps/desktop/{protocol.c,client.c,input.c,desktop.h,
protocol.h}` for the desktop) and passes after it. This round touches USER and the desktop. The protocol gains an
optional third word in an existing request and no opcode. The kernel is not touched.

1. **A window of this process the desktop names is the top of the candidates** (`input.c` `WindowFromPoint`,
   `point_within`).
   - The review's case: two overlapping windows A and B of one process, B above A in USER (created later). The
     user clicks an exposed part of A. The desktop raises it (`apps/desktop/input.c` `desk_focus`: `order =
     ++d->order`); USER's activation sets the foreground window without restacking (`u32_pointer_top` still
     answers B at the overlap). Round 6 restarted the unrestricted local search after the desktop's answer and
     returned B, which USER has on top, although the desktop named A.
   - Now the search runs in the named window's tree only (`point_within`, as round 5's did) and keeps every check
     of the local search (round 6: hidden and disabled windows are no candidates, Microsoft Learn
     WindowFromPoint; `HTTRANSPARENT` passes on). The order is Wine's. `server/window.c`
     `get_window_children_from_point` (line 982) lists a window's children at the point before the window itself,
     siblings from the top down. `dlls/win32u/window.c` `window_from_point` (line 2572) walks that list: another
     thread's window is taken as `HTCLIENT` and returned (lines 2599-2603), and `HTTRANSPARENT` goes to the next
     entry (2606-2611).
2. **A named tree that passes the point on sends the question down the desktop's order** (`input.c`
   `WindowFromPoint`, `desktop_window_at`; `apps/desktop/{input.c,client.c,protocol.c,protocol.h,desktop.h}`).
   - Wine's list holds every process's windows at the point, so after a transparent or disabled window the next
     candidate can be another program's window. Only the desktop knows that order. A `DESK_V3_WINDOW_AT`
     request may now carry 12 bytes: x, y and the HWND of the window USER passed over. The desktop answers with
     the topmost window holding the point below that one (`desk_win32_window_at(d, x, y, below)`, using the same
     `desk_layer_above` order; the shell's areas still answer 0, and a window the desktop does not know restarts
     from the top). An 8-byte request is answered as before, so an older USER is unaffected.
   - USER walks: a window of this process → `point_within`; another process's window → its child at the point
     (`u32_foreign_window_at`, as before); 0 → no window. Each answer lies strictly below the previous one, so the
     walk ends after one question per window at the point. `POINT_WALK` (8) bounds it anyway: a window that
     vanished between two questions restarts from the top. After the bound, or when the desktop does not answer,
     the local search decides as in round 6.
   - This closes round 6's open point "the answer is this process's next window at the point, without the
     desktop's order against other processes' windows between the two".
3. **The common case asks the desktop nothing** (unchanged from round 6). Over the foreground window or a
   `WS_EX_TOPMOST` window of this process, USER reads the window server's tree once (`foreign_covers`) and asks
   the desktop only when another process's topmost window covers the point. A full-screen lease answers locally
   (fx-wormsmatch). The desktop is asked over any other window of this process, and over no window of this
   process when another process's window covers the point.

**Tests:**

- USER, `tests/host/win32/user32/wormsmouse_foreign_test.inc` `test_wormsmouse_round7` (production USER). The
  fixture's fake desktop answers from a stacking list `window_at_order`, honouring the request's third word
  (`user32_test.c` `fixture_window_at`, `window_at_below`, `window_at_last_below`).
  - Section 1: A raised over B in the desktop, not in USER, another process's window behind both. Round 6: "B over
    A's child, B over A". Now: A's child, A (one desktop question each).
  - Section 2: the desktop's order T (`HTTRANSPARENT`), G (another process), U. Round 6: U, one question. Now: G,
    two questions, the second below T. D (disabled) over G over U: round 6 U, now G. Order T, U, G: U. Only T at
    the point: round 6 U, now NULL. A desktop that keeps naming T: round 6 one question, now eight, then U from the
    local search.
  - Round 6 section 3 now gives the fake desktop the order D (or T), Under, the other process, and expects two
    questions; round 6's code asks one.
- Desktop, `tests/host/desktop/v3_test.c` `wormsmouse_round7` (production desktop). X and Z belong to one
  program and Y to another, all at P, in the desktop's order X, Z, Y. From the top: X; below X: Z; below Z: Y;
  below Y: 0; below an unknown HWND: X. The client parser accepts 8 or 12 bytes and rejects 16; the server
  answer keeps its zero third word. Round 6's desktop rejects the 12-byte request
  (`v3_test.c:3869: r7_window_at: Assertion '!desk_v3_receive(&d,root,&m)' failed`). `test_v3.py` checks the PASS
  line.

**Cost (host, production USER fixture, ASan/UBSan `-O1`, 2000 calls each, `wmo7_cost`):**

| WindowFromPoint at | w32srv requests | desktop questions | µs/call |
|---|---|---|---|
| the foreground window, no other process's window there | 2000 | 0 | 17.5-19.7 |
| this process's topmost window, no other process's window there | 2000 | 0 | 17.5-18.8 |
| the desktop-named window A, raised over B in the desktop | 0 | 2000 | 13.0-14.0 |
| T (`HTTRANSPARENT`) above another process's window G | 4000 | 4000 (2000 below T) | 40.7-45.5 |

On round 6's code the same fixture measured 17.3, 17.2, 16.9 and 19.5 µs/call, but returned the wrong window in
the last two rows. The fixture's desktop and window server answer at once, so these figures are USER's own cost
per call. On the T23 each desktop question adds one desktop turn and each w32srv request one w32srv round trip.
This round does not measure those on hardware. The walk's extra question appears only where a window the desktop
names passes the point on: an `HTTRANSPARENT` window, a disabled window, or a window none of whose tree holds the
point. In the last row, the two w32srv requests per call are `u32_foreign_window_at`'s reads of G's record and
children, the same as round 6 for any foreign answer.

ABI and protocol: no new constant, record, syscall, devctl or desktop opcode. `DESK_V3_WINDOW_AT` keeps its
number and answer; its request may be 12 bytes (`protocol.h`, `protocol.c`). `scripts/test/host_kernel_tests.sh
--abi`: 4982 layout checks, 124 devctl commands, 127 desk opcodes distinct (unchanged). `docs/developer-api.md`
is regenerated with the `protocol.h` comment.

## Sources

- https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getcursorpos
- https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcursorpos
- https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getmessagepos
- https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-mouse_event (remarks)
- https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa
  (SPI_GETMOUSE, SPI_GETMOUSESPEED)
- Wine 10.0, https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/server/queue.c
  (`set_cursor_pos`, `queue_hardware_message`, `merge_mousemove`, `queue_mouse_message`,
  `update_desktop_cursor_pos`; round 3: `find_hardware_message_window` line 1816,
  `queue_hardware_message` line 1891, `merge_mousemove` line 803, `set_cursor_pos` line 567) and
  https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/input.c
  (`NtUserSetCursorPos`, `get_cursor_pos`, `update_mouse_coords`; round 3: `NtUserSetCursorPos`
  line 707, `get_cursor_pos` line 735)
- Round 4, the same files re-read: `server/queue.c` `queue_hardware_message` lines 1891-1958 (cursor
  stamp 1927, foreground input 1935, `find_hardware_message_window` 1937, no receiver 1939);
  `dlls/win32u/input.c` `get_cursor_pos` line 748; and
  https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/message.c
  (`process_mouse_message` line 2443, `window_from_point( msg->hwnd, msg->pt, ... )` line 2470,
  `peek_message` MSG.pt from the server's stamp line 2798, `message_pos` lines 2941 and 3004)
- This repository: `apps/desktop/client.c:7421-7428` (DESK_V3_WINDOW_AT answered with the request token),
  `apps/desktop/protocol.h` DESK_V3_WINDOW_AT (HWND 0 for the shell or a window without a Win32
  identity), `apps/w32srv/directory.c:202` `wr_new_id` (window handles are monotonic ids)
- Microsoft Windows 98 Resource Kit (owner's media, `build/rskt`): chapter 5 "System Startup Files"
  Table 5.10; chapter 31 "Administrating with the Registry" (Win.ini entries kept); appendix H and
  chapter 24 (Pointer Speed slider, Motion tab); round 5: chapter 28 "Windows 98 Architecture",
  section "Core System Components" (`wrkc28_8.htm`: the raw input thread passes each message to the
  appropriate queue)
- Round 5: `server/queue.c` re-read: `DECL_HANDLER(set_cursor)` line 3983 → `set_cursor_pos` line 4023
  → 567 → `queue_hardware_message` line 1891 (`update_desktop_cursor_pos` 1917,
  `find_hardware_message_window` 1937, no receiver 1942, merge or queue 1950), all inside the one
  request; Microsoft Learn, https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-windowfrompoint
  ("the window that contains the point"; NULL when none);
  https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-terminatethread
  (remarks: only Windows Server 2003/XP leave the target's initial stack); this repository:
  `apps/desktop/input.c` `desk_win32_window_at` (every desktop client, native ones included),
  `apps/desktop/client.c:7421-7428` (answer `v3_win32_hwnd`, 0 without a Win32 identity),
  `docs/validation/fx-exitq3b.md` (no cleanup path reads a thread's stack)
- Round 6:
  - Wine 10.0 `server/queue.c`, re-read: `DECL_HANDLER(set_cursor)` line 3983, `set_cursor_pos` 567,
    `queue_hardware_message` 1891, `find_hardware_message_window` 1937.
  - https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/server/window.c: `is_point_in_window` lines
    891-905 (a disabled child is skipped, line 895; a disabled top-level window is not),
    `child_window_from_point` 959, `get_window_children_from_point` 982,
    `DECL_HANDLER(get_window_children_from_point)` 2509.
  - https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/window.c: `window_from_point`
    line 2572 (disabled: HTERROR and stop, 2593; another thread's window: HTCLIENT; HTTRANSPARENT: next window,
    2606-2611), `NtUserWindowFromPoint` 2622.
  - Microsoft Learn, WindowFromPoint (hidden and disabled windows are not retrieved).
  - Windows 98 Resource Kit chapter 28, "Core System Components" (`build/rskt/wrkc28_8.htm`): "The User
    component manages input from the keyboard, mouse, and other input devices and output to the user interface
    (windows, icons, menus, and so on)"; "a raw input thread area, which in turn passes each message to the
    appropriate message queue".
  - This repository: `apps/desktop/client.c` `desk_receive_turn` (at most 16 packets of a connection per turn),
    the DESK_V3_WARP case and `window_at_answer`; `apps/desktop/shell.c` (native "Always on top",
    `DESK_NATIVE_TOPMOST`); `sdk/win32/user32/upper.c` `track_tick` (50 ms); `sdk/win32/user32/inject.c`
    `mouse`; `src/probes/desktop_v3/peer.c` (another WARP sender).

- Round 7:
  - https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/window.c, re-read:
    `list_children_from_point` line 2531 (one `get_window_children_from_point` request for the whole list),
    `window_from_point` 2572 (disabled: `HTERROR`, 2592-2597; another thread's window: `HTCLIENT`, 2599-2603;
    `HTTRANSPARENT`: next window, 2606-2611), `NtUserWindowFromPoint` 2622.
  - https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/server/window.c, re-read: `is_point_in_window`
    891, `get_window_children_from_point` 982 (children at the point before their parent, siblings from the top
    down), `DECL_HANDLER(get_window_children_from_point)` 2509.
  - Microsoft Learn, https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-windowfrompoint
    (hidden and disabled windows are not retrieved).
  - This repository: `apps/desktop/input.c` `desk_focus` (a focused client is raised: `order = ++d->order`),
    `desk_win32_window_at`; `apps/desktop/desktop.h` `desk_layer_above`; `sdk/win32/user32/input.c`
    `u32_pointer_top`, `point_search`.

## Open points

- T23 confirmation of the record above in WA gameplay (lead).
- Windows 98 threshold acceleration (SPI_GETMOUSE `{6,10,1}` reported but not applied): owner's choice;
  it would change the desktop pointer as well.
- The desktop path's GetCursorPos is still the position of the newest pointer event USER read from the
  desktop (the desktop owns that position); only the routed path reads the position at call time.
  Since round 3 a move sent before a SetCursorPos no longer moves it back.
- Round 3: SetCursorPos's last error for a warp the route refuses is `ERROR_ACCESS_DENIED` (5), a
  project choice (Wine 10.0 sets none).
- Round 4: `WindowFromPoint` keeps its foreground and lease shortcuts, so a foreign topmost window
  over the foreground window is still not reported there (fx-xprocwin's documented exception).
  Closed in round 5 for the foreground shortcut (only the lease shortcut stays).
- Round 4: `foreign_covers` sees only Win32 windows (the window server); a native desktop window over
  this process's window asks no question, and this process's window receives the warp's move.
  Closed in round 5 for the warp (the desktop names every receiver). `WindowFromPoint` still asks the
  desktop only when the window server shows another process's window at the point, so over this
  process's window under a native window it answers this process's window, and it keeps fx-xprocwin's
  250 ms per-point reuse of the window server's answer (Delphi idle cost). Closed in round 6 (no
  reuse; the desktop is asked over this process's windows below the foreground window).
- Round 4: a capture is honoured without checking that the capturing thread is the foreground input
  (Wine uses only the foreground input's capture).
- Round 4: held buttons are stamped per thread (the cursor before the call, then that thread's own
  pending moves); the channel order across threads is not kept in the per-thread queues.
- Pre-existing since round 1: a move that the same channel read as the WARP's RESULT drained, after
  that RESULT, is pending when SetCursorPos regains control and counts as sent before the warp (it is
  merged into the warp's move). Closed in round 5 (the warp takes effect at its RESULT).
- Round 5: a thread terminated inside SetCursorPos's wait loses its warp in USER (its record is
  freed; the desktop applied the warp): GetCursorPos keeps the previous position until the next move.
  Closed in round 6 (the record stays until its RESULT).
- Round 5: `system_clipboard.c` keeps its stack-local `clip_rpc` records in the `pending` list (same
  class as finding P1; not in this directive's path).
- Round 5: injected mouse input (`inject.c` `mouse`, SendInput/mouse_event) takes the keyboard focus
  window when WindowFromPoint now answers NULL (desktop answer 0), as it already did over no window.
- Round 6: the round-5 open points on the separate WINDOW_AT (decision 1), WindowFromPoint's 250 ms reuse and
  native windows over this process's window are closed. The exception is a native topmost window over the
  foreground window or over a topmost window of this process: WindowFromPoint still answers this process's
  window there (see round 6, item 2).
- Round 6: when the desktop names a window of this process that the local search passes over (disabled,
  HTTRANSPARENT), the answer is this process's next window at the point, without the desktop's order against
  other processes' windows between the two.
- Round 6: an orphaned warp record whose RESULT never comes (desktop gone) stays until the process detaches,
  one per thread terminated in SetCursorPos.
- Round 6: WindowFromPoint's per-call cost on the T23 (a w32srv or desktop round trip per call) is not measured.
- Round 7: round 6's open point on a passed-over named window (no cross-process order below it) is closed: the
  question goes down the desktop's order.
- Round 7: USER's activation does not restack this process's windows, while the desktop raises the window it
  focuses. WindowFromPoint now follows the desktop's order wherever it asks. USER's own z values still decide in the
  local shortcuts (foreground or topmost window with no other process's window there; a full-screen lease) and in
  the local search after `POINT_WALK` or without a desktop answer.
- Round 7: WindowFromPoint's per-call cost on the T23 is still not measured (host figures in round 7).
