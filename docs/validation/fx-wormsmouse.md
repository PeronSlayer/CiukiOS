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
  wheel record take the new position (Wine merge); without one, one MOTION code 0 record at the new
  position is queued (Wine set_cursor_pos). Raw code 1 records (DirectInput) are never touched. A WARP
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
queued their own position record; `refused` window mismatches; `gets` GetCursorPos calls and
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

## Sources

- https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getcursorpos
- https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcursorpos
- https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getmessagepos
- https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-mouse_event (remarks)
- https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa
  (SPI_GETMOUSE, SPI_GETMOUSESPEED)
- Wine 10.0, https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/server/queue.c
  (`set_cursor_pos`, `queue_hardware_message`, `merge_mousemove`, `queue_mouse_message`,
  `update_desktop_cursor_pos`) and
  https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/input.c
  (`NtUserSetCursorPos`, `get_cursor_pos`, `update_mouse_coords`)
- Microsoft Windows 98 Resource Kit (owner's media, `build/rskt`): chapter 5 "System Startup Files"
  Table 5.10; chapter 31 "Administrating with the Registry" (Win.ini entries kept); appendix H and
  chapter 24 (Pointer Speed slider, Motion tab)

## Open points

- T23 confirmation of the record above in WA gameplay (lead).
- Windows 98 threshold acceleration (SPI_GETMOUSE `{6,10,1}` reported but not applied): owner's choice;
  it would change the desktop pointer as well.
- The desktop path's GetCursorPos is still the position of the newest pointer event USER read from the
  desktop (the desktop owns that position); only the routed path reads the position at call time.
