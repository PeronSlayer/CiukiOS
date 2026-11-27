# fx-scperf — StarCraft (640x480x8 DirectDraw) frame pacing

Directive: `docs/directives/fx-scperf.md`. Evidence: trial logs upd12q (round 1) and upd12r (round 2, build
710c8242e, StarCraft pid 38), kept privately in `legacy/local/physical/`.

## Round 1 (2026-11-23/24)

- The 8-bpp lease converted every frame (`path=convert`, 8.5 ms average, 52 ms peak): an identity INDEX8 table now
  counts as exact (`path=direct`), `swdib_write` stores words, and DirectDraw sends damage rectangles.
- The kernel copy ran under the DirectDraw lock: it now runs with the lock released; Flip waits for it.
- The pacing worker runs at THREAD_PRIORITY_HIGHEST; a whole frame goes out at least once a second.

## Round 2 (2026-11-24)

Findings (gameplay medians over 223 one-second windows):

- The game thread was blocked 215 ms a second, and in 161 of 223 seconds its longest call was the FRAME
  (median 19 ms, max 27 ms). Cause: two pacing grids. The kernel's FRAME (`display_present.c frame()`) sleeps until
  `next_frame`, set from the completion tick (`cvp_present_deadline`); DirectDraw decided a frame was due from the
  clock it read before the call. Once a copy crossed a slot boundary, every later call entered the kernel a slot early
  and slept there. Both read the same tick (CLOCK_MONOTONIC = `g_ticks`, `proc/clock.c`).
- An empty PeekMessage made about five loops over all 512 window slots (4,388-byte records, 2.2 MB) and a
  W32_S_YIELD to any ready thread: about 30 % of the game's CPU samples, 3,411 yields a second.
- Desktop CPU behind the lease follows the mouse (29 ms/s without input, 259 ms/s median above 150 events/s): the
  kernel's direct input route stays unarmed for a program that neither captures the pointer nor uses DirectInput
  (`route=no-pointer-window`). Not changed (open decision).

Decisions taken in the implementation:

- DirectDraw takes its frame slots on the kernel's grid, after the FRAME returns (`dd_slot_after`); WaitForVerticalBlank
  uses the same grid.
- PeekMessage's yield carries `W32_S_YIELD_PROCESS`: it yields only while a thread of the same process is ready at its
  level or above (`task_yield_process`). SwitchToThread and Sleep(0) keep `task_yield`.
- The empty-PeekMessage loops stop at `u32_window_end`, one past the highest window slot ever used.
- New records: `[display] present-cadence` (kernel, per lease record window) and `[ddraw] cadence` (DirectDraw, every
  ~2 s, written by the pacing worker outside the lock).

Sources:

- Microsoft Learn, PeekMessageA (PM_NOYIELD described only in terms of WaitForInputIdle):
  https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-peekmessagea
- wine-devel, 2005-08, "test case demonstrating PeekMessage give up timeslices" (quotes the Win32 SDK text
  "PM_NOYIELD has no effect on 32-bit Windows applications"):
  https://www.winehq.org/pipermail/wine-devel/2005-August/039025.html (the archive refuses automated fetches; the
  quotation is from the search index)
- ReactOS `co_IntGetPeekMessage` and Wine 10.0 `NtUserPeekMessage` (NT model: yield on an empty queue), as cited in
  `docs/validation/fx-hlplay-soft.md`.
- Microsoft, IDirectDrawSurface Lock/Unlock (DDERR_WASSTILLDRAWING only while a blit is in progress; Unlock reports no
  wait): https://learn.microsoft.com/en-us/previous-versions/ms858221(v=msdn.10)

Host evidence (fixtures, not the trial machine):

| measure | before | after |
| --- | --- | --- |
| FRAME calls sleeping in the kernel pacing wait, 3 s at 60 frames/s with a 3 ms copy | 180 of 181, 2,281 ms | 0 |
| game thread held per second / longest call | 941 ms / 17 ms | 180 ms / 3 ms |
| empty PeekMessage, 29 windows, host ASan build | 4,517-4,993 ns | 1,150-1,320 ns |

Records to read on the trial machine: `[display] present-cadence ... paced=0`, `over20/gaps`; `[ddraw] cadence ...
game_max_us` about the copy time; `[win32] activity` of the game's main thread without `longest=Display:513:3:19..27`.

## Round 3 (2026-11-24): the mouse of a full-screen program without capture

Lead decision 1 of round 2: a full-screen program that neither captures the pointer nor uses DirectInput gets the
kernel's mouse route; the desktop does no per-turn work behind the lease beyond input. On upd12r StarCraft's lease
logged `route=no-pointer-window` for the whole session, and the desktop's CPU followed the mouse (29 ms/s without
input, 259 ms/s median above 150 events/s): every event was a whole desktop turn (`ipc-recv` 0.55 ms, `input` 0.48,
`heartbeat` 0.41, `render` 0.22 per turn with no frame composed).

Windows 98 reference: "As the various input devices generate interrupts, the interrupt handler converts these
interrupts to messages and sends the messages to a raw input thread area, which in turn passes each message to the
appropriate message queue" (Windows 98 Resource Kit, chapter 28, User component; `build/rskt/wrkc28_8.htm`). "A
window receives a mouse message when a mouse event occurs while the cursor is within the borders of the window, or
when the window has captured the mouse" (Microsoft Learn, About Mouse Input,
https://learn.microsoft.com/en-us/windows/win32/inputdev/about-mouse-input). The shell is not on that path.

Decisions taken in the implementation:

- COVER route (`abi.h CIUKI_INPUT_LEASE_COVER`, new field `ciuki_input_lease.window`): the desktop arms the route
  when the lease holder's focused window covers the leased screen and no visible window of the same program is
  stacked above it there (`apps/desktop/input.c lease_cover_why`), with or without a capture by that window. Then
  every pointer position is inside that window, so routing every motion and button to it gives the messages the
  desktop's `desk_hit` path gave. A capture by another window of the program keeps the captured route; a pointer
  state of another window (clip, relative, hidden) without a capture keeps the desktop's path (`pointer-window`).
- The taskbar, the top bar and other programs' windows do not prevent the route: nothing of the desktop is shown on
  a leased screen (`redraw_frame` composes nothing, USER draws only the holder's own windows). Before, the bar stayed
  stacked above a mode smaller than the desktop (`desk_v3_restack` lifts only a window covering the whole desktop),
  so the desktop path sent clicks in the leased screen's top `DESK_TOPBAR` rows to the invisible shell.
- Each routed record names the target window in its `generation` field (the desktop's V3 window id, the id of a
  `DESK_MOTION` packet). USER (`sdk/win32/user32/desktop.c lease_input_drain`) reads without a capture only when the
  queue status page says the route is a COVER route (`CIUKI_W32_QUEUE_LEASE_COVER`) and only through
  `CIUKI_INPUT_LEASE_COVER_FD`, which the kernel answers only while the route is a COVER route: a captured route's
  records are never taken by a reader that would have to drop them (their unread buttons still go back to the
  desktop at its disarm, fx-phantomclick). Each record goes to the window it names; USER hit-tests inside it as for
  the desktop's packets.
- DirectDraw exclusive and CDS OpenGL (the mode-sized drawable after the carrier) are covered by the same rule; a DOS
  full screen keeps its own path (the kernel refuses the route, `display_dos_fullscreen_active`).
- The desktop's loop while the screen is leased (`apps/desktop/desktop.c`): the frame stage is skipped (its no-op
  outcome kept by `desk_lease_frame_skipped`), and only the clients its last `poll()` found readable are read; a
  quiet client's poll is its drain proof for the PING verdict (`desk_receive_skip`: empty before the poll started).
  Keys keep the desktop's path (Alt+Tab, the Windows key; Ctrl+Alt+Del is the kernel's secure attention, which
  disarms the route).

Records to read on the trial machine:

- `[input] lease route=armed holder= ... cover=1 window=N` once per arm; `[desktop] lease ... route=armed-cover`
  (or the reason: `not-covering:x,y,wxh/WxH` with the focused box and the leased screen, `covered`,
  `pointer-window`).
- `[input] lease latency holder= cover= window_ms= records= reads= avg_us= max_us= over1ms= over4ms= over16ms= lost=`
  every 2 s of reads: queue-to-read time of the routed records (TSC). `[input] lease route=disarmed ... cover=
  latency_avg_us= latency_max_us= over4ms= renews=` at the end.
- `[desktop] lease window_ms= holder_msgs= others= inputs= top= route= turns= busy_us= wakes=input:a,ipc:b,timer:c,other:d
  receives= skipped= renders_skipped=`: the desktop's turns per 2 s sample during the lease and what woke them.
- fx-sclat (`docs/validation/fx-sclat.md`): `[input] lease split` after each latency record and `[input] lease
  route-split` after each disarm record split the latency by whether the program was asking for messages.

Host evidence: `tests/host/lease_input_test.c` (COVER arm, stamps, cover-only read, renewals, latency and disarm
records), `tests/host/desktop/v3_test.c` (`scperf_cover_route_test`, `scperf_receive_skip_test`),
`tests/host/win32/user32/user32_test.c` (COVER drain), `tests/host/win32/kernel_core_test.c` (queue status flag).
