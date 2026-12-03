# fx-w32resize: Win32 window move and size as on Windows 98

Owner report, 2026-11-27 15:29, trial machine on upd12v (S3 Savage, 1024x768):
resizing WinRAR 5.x's window makes it flicker and stop responding. Area task:
how a Win32 top-level window is moved and sized on CiukiOS against Windows 98,
every difference fixed. Host evidence only; QEMU and hardware runs are listed in
the implementer report (`build/codex/w32resize-report.md`).

## What the trial log shows (`build/codex/evidence/boot-086-upd12v.log`)

- WinRAR is pid 30 (start 257.8 s, window 15 shown 264.8 s). Two desktop
  drags of its frame end at about 313 s (`interact kind=drag frames=9 ms=755
  fps=11 input_lag_max_us=171000`) and 321 s (`frames=19 ms=571`).
- From 315 s to the window's destruction at 351 s WinRAR's thread runs
  200-420 ms of user time a second, its longest calls `Sleep` (16 ms, the
  1 ms pause of USER's wait for a desktop answer) and IPC with w32srv; the
  desktop is 60-90 % busy (`turn-cost busy_ms=1234..1837/2000`,
  `ipc-recv` up to 1426 and `ipc-message` up to 1236 a window).
- The desktop's close request reaches USER at about 327 s (`[user32] close
  phase=request`), WM_CLOSE is handled only at 351 s; four clicks on the
  second toolbar reach USER 27-34 s after the press (`click-delay
  desk_ms=27015..32436`). No `not-responding` record: the program kept
  pumping, so neither the 5 s PING rule nor the full-transport rule fired.
- The `syscall-slow ... name=Service op=512 action=7` records of pid 7 are
  w32srv's own `W32_SVC_WAIT`, its idle wait with a 5 s timeout
  (`src/kernel/include/ciuki/w32_transport.h`). The wait is a deliberate
  wait; it is reported because time inside it was not blocked (for example
  1860 of 5038 ms at 358-363 s): `kwait_wait_until(&w32_changed, ...)`
  (`proc/win32/service.c`) is woken by every channel send in the system
  (`proc/channel.c` calls `w32_changed_wake()` on each send), so under load
  w32srv is woken, rescans its links and waits for the CPU again many times
  a second. They are a symptom of the message traffic, not a server stall.

## Causes found in the code

1. Every pointer motion of a size drag queued a `DESK_CONFIGURE`
   (`desk_resize` -> `v3_configure`); v3 CONFIGUREs were never coalesced
   (only the v2 branch of `desk_queue` did), so a program that needs
   100-250 ms per WM_SIZE and repaint had up to 128 stale sizes (64-message
   ring + 64 overflow) ahead of its input. Each one cost WM_SIZE, a new kernel
   surface, a synchronous `DESK_V3_RESIZE`, a full invalidation and repaint.
   That backlog is the 25-36 s of busy work and late clicks above.
2. The desktop accepted a `DESK_V3_RESIZE` only for its newest serial and
   the current frame. During a drag the frame had always moved on, so nearly
   every RESIZE was refused (-ENOENT): USER kept the old surface while its
   window rectangle and the program's layout followed the proposal, and the
   compositor stretched that old surface over the new frame. The image
   alternated between a stretched old layout and the real one: the flicker.
3. An accepted RESIZE replaced the surface with a fresh, zeroed (black) one
   that the desktop showed at once, and USER invalidated and erased the whole
   window on every step: black flashes, then the erased background before the
   controls repainted.
4. A step's paints were published at the 17 ms pacing in the middle of the
   parent's erase and the children's paints (EndDeferWindowPos placed and
   erased child after child).
5. The program never saw the modal loop: no WM_ENTERSIZEMOVE, WM_SIZING,
   WM_MOVING, WM_EXITSIZEMOVE, no WM_GETMINMAXINFO at its start, no
   GUI_INMOVESIZE. Programs that defer layout to WM_EXITSIZEMOVE, adjust the
   drag rectangle in WM_SIZING or pause in WM_ENTERSIZEMOVE behaved
   differently than on Windows.
6. Without "Show window contents while dragging" a move showed the outline
   but a size still resized live; the outline was a black/white ring, not the
   inverted band Windows draws.
7. A window dragged by its client area did not move: USER made the mouse
   message from its own hit test instead of the window's WM_NCHITTEST answer
   (a captionless window answering HTCAPTION got WM_LBUTTONDOWN), and
   DefWindowProc ignored WM_NCLBUTTONDOWN(HTCAPTION) and sizing-border codes
   on top-level windows (the `SendMessage(WM_NCLBUTTONDOWN, HTCAPTION, 0)`
   idiom did nothing).

## Windows 98 behaviour and sources

- Microsoft Learn, [WM_ENTERSIZEMOVE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-entersizemove):
  "Sent one time to a window after it enters the moving or sizing modal
  loop. The window enters the moving or sizing modal loop when the user
  clicks the window's title bar or sizing border ..."; "The system sends the
  WM_ENTERSIZEMOVE message regardless of whether the dragging of full
  windows is enabled." [WM_EXITSIZEMOVE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-exitsizemove):
  "Sent one time to a window, after it has exited the moving or sizing modal loop."
- [WM_SIZING](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-sizing)
  and [WM_MOVING](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-moving):
  lParam is "a RECT structure with the screen coordinates of the drag
  rectangle. To change the size or position of the drag rectangle, an
  application must change the members of this structure"; wParam is the
  WMSZ_ edge (1 left ... 8 bottom right).
- [WM_GETMINMAXINFO](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-getminmaxinfo):
  the minimum and maximum tracking sizes are the limits of sizing with the borders.
- [SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa)
  SPI_GETDRAGFULLWINDOWS / SPI_SETDRAGFULLWINDOWS: whether full windows are
  dragged. Windows 98 sets it in Display Properties > Effects ("Show window
  contents while dragging"; Microsoft Windows 98 Tips and Tricks,
  [cc767067](https://learn.microsoft.com/en-us/previous-versions//cc767067(v=technet.10)))
  and in Folder Options > View > Advanced (KB Q186299). KB Q132606 notes
  that many programs draw their own ghost rectangle. No primary source found
  states Windows 98's default; CiukiOS keeps its existing default (on).
- [IsHungAppWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-ishungappwindow):
  "An application is considered to be not responding if it is not waiting
  for input, is not in startup processing, and has not called PeekMessage
  within the internal timeout period of 5 seconds."
- [Window Class Styles](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-class-styles):
  CS_HREDRAW "Redraws the entire window if a movement or size adjustment
  changes the width of the client area", CS_VREDRAW the same for the height.
  [WM_NCCALCSIZE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-nccalcsize):
  "If wParam is TRUE and an application returns zero, the old client area is
  preserved and is aligned with the upper-left corner of the new client area."
  [WM_ERASEBKGND](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-erasebkgnd):
  DefWindowProc erases with the class background brush.
- [EndDeferWindowPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enddeferwindowpos):
  "Simultaneously updates the position and size of one or more windows in a
  single screen-refreshing cycle."
- [About Messages and Message Queues](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-messages-and-message-queues)
  and [GetMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getmessage):
  WM_PAINT is combined per window and retrieved only when no sent, posted or
  input message waits.
- [WM_NCLBUTTONDOWN](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-nclbuttondown):
  "DefWindowProc tests the specified point ... If appropriate, DefWindowProc
  sends the WM_SYSCOMMAND message to the window."
- Wine 10.0 (local `build/external/wine-10.0`), where it follows Windows:
  `dlls/win32u/defwnd.c` `sys_command_size_move` (WM_GETMINMAXINFO, a
  RDW_UPDATENOW repaint, WM_ENTERSIZEMOVE, per mouse move WM_SIZING or
  WM_MOVING then SetWindowPos with full drag, HCBT_MOVESIZE, WM_EXITSIZEMOVE,
  then the outline's single SetWindowPos or Esc's restoration; the capture
  point is the thread's `message_pos`), `draw_moving_frame` (PatBlt
  PATINVERT with GRAY_BRUSH over an SM_CXFRAME band), `handle_nc_lbutton_down`
  (HTCAPTION -> SC_MOVE, sizing codes -> SC_SIZE + WMSZ_),
  `dlls/win32u/message.c` `process_mouse_message` (the hit-test code of the
  window's WM_NCHITTEST makes the WM_NC* message).
- Windows 98 Resource Kit (`build/rskt`): no text on full-window drag or the
  move/size loop was found (searched "dragging", "Effects tab", "not
  responding").

## Decisions

1. **Who owns the drag.** The desktop keeps tracking the pointer over the
   frame it draws (it alone knows the frame, and a program that stops
   pumping can still be moved, which Windows 98 could not do). The program
   sees exactly Windows' modal loop through a new notification,
   `DESK_V3_SIZEMOVE` (137, the next free opcode after
   `DESK_V3_THREAD_EVENT` 136): BEGIN at the press (WM_GETMINMAXINFO, the
   track sizes told to the desktop, a RDW_UPDATENOW repaint,
   WM_ENTERSIZEMOVE, GUI_INMOVESIZE), each CONFIGURE of the loop a step
   (WM_SIZING or WM_MOVING, then SetWindowPos's messages, the program's
   adjusted rectangle placed and told to the desktop), END at the release
   (HCBT_MOVESIZE, WM_EXITSIZEMOVE). The pace is the program's: the desktop
   keeps at most one step unacknowledged; newer positions wait and the
   newest is sent at the ACK (`DESK_SIZEMOVE_ACK`), as Windows' loop takes
   the next WM_MOUSEMOVE only after the previous SetWindowPos.
2. **One WM_SIZE and one paint per step.** A step's invalidations are painted
   at once (RDW_UPDATENOW | RDW_ALLCHILDREN) with publication held, then
   published as one update before the ACK. EndDeferWindowPos also publishes
   once.
3. **No stale or black areas.** The desktop accepts the RESIZE of the step in
   flight after the frame moved on and shows a surface that does not match
   its frame unscaled at the top left, the rest in the window colour (never
   stretched); USER carries the old bits into a new surface (top left) and
   fills the rest with the class colour before the desktop can show it.
4. **Exposure only.** A plain resize of a top-level window invalidates what
   it exposed and the menu/scroll bands, unless the class has CS_HREDRAW or
   CS_VREDRAW for the dimension that changed (or the menu bar changed
   height). One existing host check that expected a repaint after a top-level
   window *shrank* (class style 0) now grows the window instead
   (`tests/host/win32/user32/user32_test.c`, fx-t31-ddraw hidden windows).
5. **Outline mode.** Without full drag a size shows the outline too and makes
   one placement at the release, after END; the outline (move and size, and
   USER's DESK_V3_TRACK_OUTLINE) inverts the scene under it (XOR 0x808080, the
   PATINVERT of a gray brush) in disjoint bands.
6. **Coalescing.** An unsent v3 CONFIGURE of the same window, state and style
   is replaced in place in the transmit ring and overflow; USER replaces a
   CONFIGURE waiting at the tail of a busy thread's event queue.
7. **Client-area drag.** USER makes mouse messages from the window's own
   WM_NCHITTEST answer (HTNOWHERE/HTERROR keep USER's test); DefWindowProc
   turns a top-level WM_NCLBUTTONDOWN on HTCAPTION/sizing codes/HTSYSMENU
   into SC_MOVE/SC_SIZE/SC_MOUSEMENU and a caption double click into
   maximise/restore; USER's own loop anchors at the message position and
   ends in Wine's order.
8. **Hung-application rule unchanged.** It already matches Windows: a PING is
   answered by every pump (GetMessage, PeekMessage and USER's own waits) and
   "Not responding" needs 5 s without an answer, or a full transport with no
   read for 5 s (DESK_HUNG_NS). WinRAR was never marked hung.
9. **Kernel waits not changed here.** The w32srv `syscall-slow` records come
   from every channel send waking the global Win32 wait queue; a targeted
   wake is a kernel change for its own directive (report, decision 3).

## Host evidence

New and changed host tests (exact commands and results in the report):
`tests/host/win32/user32/w32resize_test.inc` (USER fixture, a WinRAR-like
window: ReBar-like band with a toolbar, a list and a status bar laid out with
DeferWindowPos, sized step by step) and `w32resize_desktop` in
`tests/host/desktop/v3_test.c` (production desktop with a client that applies
its steps late). On the sources before the change the USER test reports 18
failures and the desktop test 13; after it, none.
