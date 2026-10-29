# F5-10A continuation boundary

Research before implementation, 2026-10-19. Amendment 1 is the scope.

Primary sources inspected:

- Microsoft Windows 98 Resource Kit, local main checkout
  `build/rskt/wrkc24_3.htm`, Display Minidrivers: the 32-bit DIB engine
  performs memory graphics. The [archived chapter](https://library.thedatadungeon.com/msdn-2000-04/rk98book/html/wrkc24_3.content.htm)
  was unavailable through the web transport; the local book was read.
- Microsoft [SetWindowPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos)
  and [DestroyWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-destroywindow):
  sibling insertion, topmost bands, owner constraints, automatic dependent
  destruction, and the public same-thread destruction restriction.
- Microsoft [ExitThread](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-exitthread)
  and [TerminateThread](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-terminatethread):
  ordinary detach versus forced termination without DLL thread-detach callbacks.
- Microsoft [DrawIconEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawiconex),
  [CreateDIBitmap](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-createdibitmap),
  [GetClipboardData](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getclipboarddata),
  [palette messages](https://learn.microsoft.com/en-us/windows/win32/gdi/palette-messages),
  and [SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa):
  separate image/mask copying, combined AND/XOR, DIB conversion, palette
  notification recipients and action-dependent setter arguments.
- Microsoft [Interpreting Mouse Axis Data](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418272(v=vs.85)):
  absolute DirectInput mouse coordinates accumulate raw relative motion from
  an unspecified origin, independently of the cursor and Control Panel speed.

The live Microsoft references document retained API semantics, not measured
Windows 98 parity. Period Platform SDK retrieval remains a source limitation.
The checked-in f5-10B and f5-11 records and actual published interfaces are the
integration reference; no Wine USER implementation is used.

Decisions: extend v3 only with WINDOW_ORDER, preserving existing opcode values
and frames. USER keeps ownership of its window ledger, event delivery and
surfaces; GDI owns conversion and raster operations through the existing
1068-byte PE32 DIB descriptor. Cross-thread dependent destruction uses a private
same-process sent request on the owning thread. Forced cleanup releases USER
resources without invoking the victim's procedures. DLL detach integrates normal
thread/process exit. The existing ntdll `w32_server_exchange` holds the shared
PEB lock over the entire BEGIN/WRITE/READ transaction for USER, kernel32 and
advapi32; DLL-local request-buffer locks do not replace this process-wide lock.

DirectDraw uses the public lease request/release and cached poll/visible clip
seam in `w32/user_surface.h`. Only the owner thread sends lease requests and
consumes activation events. Workers read copied cached state without desktop
I/O or synchronous GUI sends. The desktop already retains the logical mode and
performs same-mode regrant on reactivation; USER preserves that tuple and clears
it immediately on deactivation/release. SPI values are shared by GUI threads
within the process and are never persisted to native desktop settings.

## Implementation record (continuation `wt/f5-10a2`)

Additional primary sources: Microsoft
[IDirectInputDevice8::SetEventNotification](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417927(v=vs.85))
(loss of acquisition is a device state change that sets the event),
[WM_PALETTECHANGED](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-palettechanged)
(sent to every top-level window, including the source; wParam = the window that
changed the system palette) and
[SetDIBits](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setdibits)
/ [GetDIBits](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getdibits)
(scan lines are numbered in the caller's DIB orientation).

- **WINDOW_ORDER (77).** Wire and semantics in `docs/design/desktop-shell.md`.
  `SetWindowPos` sends it for top-level windows after PLACE and restacks the
  local sibling ledger with the same rules; `SetWindowLong(GWL_HWNDPARENT)`
  sends OWNER for a same-process top-level owner and refuses cycles and child
  owners with error 87. The SWP sentinels never name a window, even when a
  window handle has the same numeric value.
- **Lifecycle.** `u32_destroy` has three modes: NORMAL (DestroyWindow; a
  dependent owned by another thread of the process is destroyed on that thread
  by the private `U32_DESTROY` sent request, honoured only when USER itself set
  the window's request flag), VICTIM (forced: no procedure of the victim runs,
  live dependents still get WM_DESTROY on their own thread) and TEARDOWN
  (process detach: no callbacks, no sends, the desktop connection close drops
  every window at once). `user32.dll` now has the entry `UserDllMain`:
  DLL_THREAD_DETACH destroys the exiting thread's windows on that thread and
  releases its timers, hooks, clipboard lock, desktop requests and queue
  state; DLL_PROCESS_DETACH tears everything down, including classes and
  icons. A thread without USER state costs no service transaction.
  `TerminateThread` runs no DLL detach, so kernel32 calls the exported
  `w32_user_thread_cleanup(tid)` when user32 is already loaded: the kernel's
  `SYSTEM/TERMINATE_THREAD` now reports a same-process victim TID in `result`
  (execution ABI), and a self-termination through the pseudo handle releases
  first. The service identity request `W32R_USER_CLEANUP` (index = TID, zero =
  the whole PID) is a safety net for records a failed free left behind.
- **Serialization.** USER's directory client, kernel32 and the advapi32 facade
  reach w32srv through ntdll `w32_server_exchange` (FastPebLock held across
  BEGIN/WRITE/READ): one transaction at a time per process. Host evidence
  checks the actual PE imports.
- **GDI integration.** `GetClipboardData(CF_BITMAP)` converts any CF_DIB the
  service holds (1/4/8/16/24/32 bpp, BI_RGB or BI_BITFIELDS, colour tables,
  either orientation, V4/V5 headers) with gdi32 `SetDIBits` into a 32-bpp
  top-down section (the desktop is XRGB8888); truncated data is refused.
  gdi32's `scan_transfer` numbered scan lines by the bitmap's storage, which
  flipped mixed-orientation transfers; it now follows the caller's DIB.
  `DrawIconEx`: DI_NORMAL = AND then XOR through `w32_gdi_draw_icon`, DI_IMAGE
  or DI_MASK alone = SRCCOPY of that bitmap, a flicker-free brush fills first,
  invalid flags or negative sizes fail with 87. Palette callbacks: gdi32
  reports under its own lock, so USER only appends to a lock-free ring drained
  at the next USER entry (lock-order inversion otherwise); 0x030f becomes
  WM_PALETTEISCHANGING and 0x0311 WM_PALETTECHANGED, posted to every top-level
  window with wParam = the realising window (AnimatePalette: the foreground
  window). Posting rather than sending is the recorded deviation that keeps
  WndProcs out of gdi32's critical section. Activation sends
  WM_QUERYNEWPALETTE before the focus arrives.
- **SystemParametersInfo.** Process-global, never persisted
  (SPIF_UPDATEINIFILE accepted without writing); SPIF_SENDCHANGE sends (SendNotifyMessage)
  WM_SETTINGCHANGE to this process's top-level windows. Setters follow the
  per-action argument conventions: uiParam values (beep, icon spacing with a
  NULL pvParam, title wrap, menu alignment, double-click size and time, button
  swap, show sounds, keyboard preference, screen saver running with the old
  value in pvParam), pvParam values (mouse speed 1..20) and structures (mouse
  thresholds, icon title font, non-client, minimised and icon metrics, work
  area, animation). GetSystemMetrics reflects swap, double-click size and icon
  spacing.
- **DirectDraw seam** (`w32/user_surface.h`, value tuple in
  `w32/display_lease.h`): `w32_user_display_lease` (owner thread only; a
  same-mode request returns the cached grant without a transaction), `release`,
  and the worker-safe `poll`/`clip`, which copy a per-window seqlock snapshot
  of the lease tuple and the visible client area (screen coordinates, clipped
  by every ancestor's client area and the screen, minus this process's visible
  top-level windows above the root; other processes' windows are the
  compositor's). A busy slot leaves the caller's tuple unchanged instead of
  reporting a revocation. Desktop events reach the owner thread through USER's
  queue: deactivation clears the tuple before any procedure runs, a GRANTED
  event for the retained mode installs the regrant, a failed grant drops the
  retained mode.
- **DirectInput absolute axes.** Mouse X/Y accumulate the raw relative counts
  in both axis modes; absolute mode reports the running sum (no cursor
  position, no DIPROP_RANGE clamp, no reset on read), relative mode the delta
  since the last read. The wheel follows the same rule.

## fx-w32idle: blocking message waits

Round 3 applies the same event-driven contract to overlapping coordinators.
Comparing the production session wake path with Microsoft's blocking
[GetMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getmessage)
and [MsgWaitForMultipleObjects](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-msgwaitformultipleobjects)
contracts and Wine's
[queue wait/recheck loop](https://github.com/wine-mirror/wine/blob/master/dlls/win32u/message.c)
shows two private bookkeeping requirements: a session that prevents delivery
invalidates the undelivered power turn's notification, and its power deadline
cannot schedule a wake while that session retains priority. Once reset,
cancelled or completed, the session releases priority; the usual wake step
evaluates the deferred power turn against the refreshed clock and signals it
once if still pending. Delivered power callbacks retain their existing state.
Hive commit deadlines remain eligible during a hold; finite sessions keep
their own deadlines. These are CiukiOS coordination decisions derived from
the blocking model, rather than claims that Windows exposes the same private
protocol. The original queue
order, timer synthesis and round-2 race fixes remain unchanged.

Round 2 refines the same blocking contract using the Microsoft references and
Wine's [wait_message implementation](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/win32u/message.c):
internal event processing retains an absolute application timeout and checks
queue readiness again. A timer that reaches its deadline after readiness was
published must cause an immediate check, never an infinite sleep. Session and
power turns notify once per pending state; nested USER loops consume duplicate
latches and defer session RPCs until the active callback returns. After an
internal wake, USER checks application objects/queue without internal services
before retrying, so repeated service activity cannot hide input or a timeout.
The service refreshes its monotonic clock on entering each loop and immediately
before dispatching each request. Its session, power and shutdown windows thus
start at request time even after an indefinite idle sleep. These are host-tested
race and loop-order requirements, not guest residency measurements.

Research and implementation decision (host evidence only): Microsoft
[GetMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getmessage),
[WaitMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-waitmessage),
[MsgWaitForMultipleObjects](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-msgwaitformultipleobjects),
and [About Messages and Message Queues](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-messages-and-message-queues)
specify blocking queue waits, optional kernel objects, and low-priority paint
and timer synthesis. WaitMessage requires new arrivals; MWMO_INPUTAVAILABLE
also accepts existing unread input. Preserve these distinctions and the current
sent/posted/input/paint/timer delivery order. These live documents describe the
retained API contract; they are not hardware evidence for Windows 98.
The locally supplied Windows 98 Resource Kit, chapter 28, corroborates the
historical model: `wrkc28_8.htm` (User) describes asynchronous input and a
separate queue for each Win32 thread; `wrkc28_4.htm` (Multitasking) describes
preemptively scheduled Win32 threads. Its cooperative Win16 scheduling does
not justify periodic RPCs in a Win32 message wait.

Wine's [dlls/win32u/message.c](https://github.com/wine-mirror/wine/blob/master/dlls/win32u/message.c)
(get_server_queue_handle, wait_objects, NtUserMsgWaitForMultipleObjectsEx and
NtUserGetMessage) waits on the server queue handle alongside application
handles. Its wait_message rechecks driver work on queue wakes while retaining
the application's absolute timeout. Use that event-driven model; no Wine code
is copied.

Repository baseline: the production USER harness records four end-session
RPCs in 1000 ms per idle GUI thread. The guest service extends active_until
by 20 ms on every fragment, so four isolated replies keep it runnable for
80 ms/s (8 percent, excluding actual RPC work). USER additionally wakes every
10 ms and the kernel wait every millisecond. These are separate costs.

Decision: retain the existing queue and synthesis code. Extend W32_WAIT with
an internal service wake that observes desktop channel readiness and a per-thread
session latch. USER drains the transport and rechecks queue/object conditions
on that wake; only a real application wait result leaves MsgWait. Timers supply
the nearest real deadline, including kernel waitable timers. The registry
service signals the authenticated owning thread when session/power coordination
advances, and USER fetches session work only after consuming that latch.
The service waits on accepted channel readability/closure or a new connection;
fragmented transactions no longer require a runnable grace period. Dirty hive
commits retain their two-second deadline. Display defaults are refreshed while
processing traffic, rather than by a permanent idle polling deadline.
After desktop disconnection, USER keeps waiting on the session latch alone:
an already observed channel hangup cannot repeatedly wake it. Readiness uses
retained service endpoint identities, and pending secure links must name the
exact server subject and an endpoint it still owns, matching ACCEPT.

## fx-mdi: the multiple-document interface

The MDI (inventory WM-15, KB-5, KB-9) and the child-window services it
needs (WM_SIZE/WM_MOVE at creation, WM_PARENTNOTIFY, WM_CHILDACTIVATE,
minimized/maximized children, child captions, move and size, the
hierarchical WindowFromPoint, menu-bar system bitmaps and WM_MENUCHAR) are
recorded with their sources and decisions in `docs/design/win32-mdi.md`.

## fx-winpos: window-position messages (2026-10-29)

Written for directive fx-winpos (found while qualifying comdlg32, see the
fx-filedlg section of `docs/design/common-dialogs.md`). USER sent no
WM_WINDOWPOSCHANGING/WM_WINDOWPOSCHANGED, sent WM_MOVE/WM_SIZE directly and
applied WM_GETMINMAXINFO only through the desktop's limits.

### Sources (read before the code)

- Microsoft Learn: [SetWindowPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos)
  (flags, SWP_NOREDRAW: "no repainting of any kind occurs ... including
  any part of the parent window uncovered"),
  [WINDOWPOS](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-windowpos),
  [WM_WINDOWPOSCHANGING](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-windowposchanging)
  (the window may change the structure),
  [WM_WINDOWPOSCHANGED](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-windowposchanged)
  (DefWindowProc sends WM_SIZE and WM_MOVE; without it they are not sent),
  [WM_GETMINMAXINFO](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-getminmaxinfo),
  [MINMAXINFO](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-minmaxinfo),
  [WM_NCCALCSIZE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-nccalcsize),
  [ShowWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow),
  [WM_SHOWWINDOW](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-showwindow),
  [WM_QUERYOPEN](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-queryopen),
  [EnumThreadWindows](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enumthreadwindows),
  [EnumChildWindows](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enumchildwindows),
  [EnumWindows](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enumwindows),
  [DrawMenuBar](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawmenubar),
  [WM_MENUCHAR](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-menuchar),
  [WM_PARENTNOTIFY](https://learn.microsoft.com/en-us/windows/win32/inputmsg/wm-parentnotify).
- Wine 10.0 (local `build/external/wine-10.0`): `dlls/win32u/window.c`
  (`set_window_pos`, `calc_winpos`, `fixup_swp_flags`, `calc_ncsize`,
  `show_window`, `window_min_maximize`, `get_min_max_info`,
  `create_window`), `dlls/win32u/defwnd.c` (`handle_window_pos_changing`,
  `handle_window_pos_changed`), `dlls/win32u/menu.c` (`NtUserDrawMenuBar`:
  SetWindowPos with SWP_FRAMECHANGED), `dlls/win32u/message.c`
  (`process_mouse_message`: WM_PARENTNOTIFY for hardware messages),
  `dlls/win32u/sysparams.c` (SM_CYMINTRACK), `dlls/user32/win.c`
  (`enum_windows`), `server/window.c` (`get_window_list`), and as the
  oracle of Windows behaviour `dlls/user32/tests/msg.c` (WmSWP_MoveSeq,
  WmSWP_ResizeSeq, WmShowChildSeq, WmHideChildSeq, WmShowMaxOverlappedSeq,
  WmShowMinOverlappedSeq, WmShowRestoreMaxOverlappedSeq,
  WmCreateVisibleChildSeq, WmCreateMaximizedChildSeq),
  `dlls/user32/tests/win.c` (`test_enum_thread_windows`),
  `dlls/uxtheme/system.c` and `dlls/uxtheme/tests/system.c` (UXTHEME
  without an active theme).

### Decisions

- **One window-position core** (`windows.c` `u32_set_window_pos`) serves
  SetWindowPos, MoveWindow, DeferWindowPos, ShowWindow (all show commands,
  minimize, maximize, restore), the creation show, the desktop's moves,
  sizes and zooms, the interactive move and size of child windows
  (`childframe.c`), the MDI arrangement and every frame change. In
  Windows' order: WM_WINDOWPOSCHANGING (the window may change position,
  size, order and flags); the flags that change nothing are added
  (SWP_NOSIZE/SWP_NOMOVE/SWP_NOZORDER, SWP_SHOWWINDOW of a visible window,
  SWP_NOREDRAW under a hidden parent); WM_NCCALCSIZE when the size or the
  frame changes; the new rectangle, visibility and stacking; the repaint
  unless SWP_NOREDRAW; WM_CHILDACTIVATE for a child or the activation of a
  top-level window; the erase; WM_WINDOWPOSCHANGED with the final
  rectangle and SWP_NOCLIENTSIZE/SWP_NOCLIENTMOVE (and SWP_STATECHANGED
  for a minimize/maximize/restore, which Windows also reports). USER keeps
  the client rectangle each window was last told about (`u32_window.client`)
  to decide those two flags.
- **DefWindowProc**: WM_WINDOWPOSCHANGING holds a window with WS_THICKFRAME
  or an overlapped window to its WM_GETMINMAXINFO tracking sizes (the
  smallest not while minimized); WM_WINDOWPOSCHANGED sends WM_MOVE with the
  client origin and WM_SIZE with the client size and state; WM_NCCALCSIZE
  answers the client rectangle (frame and USER's menu/scroll bands);
  WM_QUERYOPEN is TRUE. A window that answers WM_WINDOWPOSCHANGED itself
  gets no WM_SIZE/WM_MOVE, as on Windows. WM_MOVE now carries the client
  origin on every path (it carried the window origin from SetWindowPos and
  the desktop before).
- **WM_GETMINMAXINFO** (`u32_minmax`) offers the Windows defaults: a child
  is maximized over its parent's client area with its frame outside, a
  top-level window over the work area (where the desktop zooms it, frame on
  the screen), tracking sizes SM_CXMINTRACK x SM_CYMINTRACK (with a border
  or caption) to SM_CXMAXTRACK x SM_CYMAXTRACK. It is sent before every
  maximize (ShowWindow, the desktop's zoom, restore to maximized), by
  DefWindowProc in WM_WINDOWPOSCHANGING and at the start of an interactive
  child move or size. The desktop is told only tracking sizes the window
  changed from the defaults (DESK_V3_LIMITS, as zero meant before), reusing
  the answer of the same SetWindowPos (one WM_GETMINMAXINFO per call).
  SM_CYMINTRACK is 27 as on Windows 98 (it was 112).
- **ShowWindow** follows Wine's `show_window`/`window_min_maximize`:
  WM_SHOWWINDOW first, except for SW_SHOWMAXIMIZED and a state change;
  WH_CBT HCBT_MINMAX may refuse the state; restoring a minimized window
  asks WM_QUERYOPEN; minimizing activates nothing; a child is raised and
  gets WM_CHILDACTIVATE only for a state change; a child of a hidden parent
  only changes WS_VISIBLE; WIN_NEED_SIZE gives an overlapped window its
  first WM_SIZE/WM_MOVE when shown. Commands that change nothing still do
  nothing (fx-hlrun). Top-level ShowWindow does not restack: the desktop
  raises the windows it shows or activates.
- **Creation.** A WS_VISIBLE window gets the show round after its creation
  messages (WM_SHOWWINDOW, WM_WINDOWPOSCHANGING, WM_WINDOWPOSCHANGED, as
  WmCreateVisibleChildSeq); the desktop already shows a top-level window
  from its CREATE packet, so nothing is placed or activated again, and the
  first erase stays with the first WM_PAINT as before. A child created
  minimized or maximized gets SIZE_RESTORED first and then its state
  through the core (MDI review finding 4).
- **Top-level windows and the desktop.** The desktop draws their frames and
  answers each DESK_V3_PLACE with DESK_CONFIGURE before its RESULT; that
  answer (`u32_window.placing`) is part of the SetWindowPos/ShowWindow that
  placed the window, so a maximize reports the desktop's zoom once. A
  DESK_CONFIGURE of the user's own move, size, zoom, minimize or restore is
  a SetWindowPos of the system (`u32_configure`): WM_GETMINMAXINFO before a
  zoom, WM_SHOWWINDOW for a visibility change, then the round; when the
  window changes the proposal (or DefWindowProc holds it to its tracking
  size) the desktop is told the result. A configuration that changes
  nothing (a display change's fresh serial) sends no message.
  GetWindowPlacement keeps the normal rectangle of maximized top-level
  windows too.
- **Frame changes**: SetMenu, DrawMenuBar and showing/hiding a window scroll
  bar are SetWindowPos with SWP_FRAMECHANGED (Wine `NtUserDrawMenuBar`,
  ShowScrollBar), so a menu bar that wraps onto another row, or loses one,
  reaches the window as WM_MOVE/WM_SIZE (MDI review finding 6). Menu item
  changes repaint the bar; the frame change is the program's DrawMenuBar.
- **Enumeration**: EnumThreadWindows is exported (TRUE when every callback
  returned TRUE, also with no window). EnumWindows and EnumThreadWindows
  report this process's windows in their stacking order, topmost first,
  inside the directory's list of every process's windows; EnumChildWindows
  goes depth first through the children in their stacking order and
  returns FALSE when there is no child (Wine `enum_windows`).
- **Hardware input**: the kernel's W32_MSG_SELECT now reports the queue
  class of the returned posted or input message in `bits`
  (`src/kernel/proc/win32/message.c`; the H1 adapter already did), and USER
  sends WM_PARENTNOTIFY for a button press only for real input, not for a
  posted WM_LBUTTONDOWN (MDI review finding 3).

### MDI design-conformance review (fx-mdi, 2026-10-29) findings

1. P1, `mdi.c` DefMDIChildProc WM_SIZE: the previous maximized child's
   WM_SETREDRAW could destroy the client and free its record; the record is
   looked up again after the callback and the switch stops when it is gone.
2. P2, SWP_NOREDRAW: the move/restack/hide repaint of children (parent,
   siblings, the window) is skipped under SWP_NOREDRAW; DCs are still
   emptied on hide.
3. P2, posted mouse messages: WM_PARENTNOTIFY only for hardware input (the
   kernel's queue class, see above).
4. P2, creation: the creation WM_SIZE is SIZE_RESTORED; the minimized or
   maximized state follows with its own WM_SIZE, so the MDI frame merges its
   menu only then.
5. P2, `menu.c` WM_MENUCHAR MNC_EXECUTE in an active menu bar runs the item
   (`choose`: a popup opens, a command item executes); the same holds for a
   mnemonic and Enter on a bar item without a popup.
6. P2, menu-bar height: DrawMenuBar's frame change resizes the frame's
   client, and DefFrameProc then MDICLIENT.
7. P2, `mdi.c` activation: the proposed child is checked again after the
   deactivation callbacks and after the restacking; a destroyed one is not
   made active.

### fx-winpos design-conformance review (2026-10-29) findings

Review `build/lead-scratch/fx-winpos-review-1415.md` of the lead tree
(commit 88590a7dd); each fix has a regression that fails with the fix
reverted.

1. P1, `mdi.c`: the merged menu bar's DrawMenuBar (augment and restore) and
   the frame title now reach the frame's procedure (WM_WINDOWPOSCHANGING, a
   desktop round trip), which may destroy MDICLIENT and its record. Every MDI
   path looks the record up again after a menu, frame or title change and
   stops when it is gone (DefMDIChildProc WM_SIZE and WM_SETTEXT, the
   WM_MDIDESTROY/WM_PARENTNOTIFY child removal through `leave_maximized`,
   WM_MDISETMENU, the teardown of a maximized child); the other paths were
   audited (activation, arrangement, scroll bars, creation and "More
   Windows" already look it up again or do not use it after a callback).
   Regression: `mdi_test.inc` `mdi_review`, a frame that destroys the client
   in WM_WINDOWPOSCHANGING while a child is maximized and while the maximized
   child is destroyed (reverted: AddressSanitizer SEGV, use after free).
2. P2, `src/kernel/proc/win32/message.c`: W32_MSG_POST keeps an input queue
   class (QS_KEY, QS_MOUSEMOVE, QS_MOUSEBUTTON, QS_HOTKEY) only for a post
   from the target's own process, whose USER turns its desktop events into
   input messages (CiukiOS has no input path in the kernel: the desktop
   sends the events to the program's USER); another process's post, or a
   class that is not a single posted/input class, is queued as
   QS_POSTMESSAGE, so WM_PARENTNOTIFY cannot be forged from outside.
   Regression: `tests/host/win32/kernel_objects_test.inc` (WM_LBUTTONDOWN
   posted with QS_MOUSEBUTTON from another process is reported as posted,
   from the own process as input, a mixed class as posted).
3. P2, `windows.c` `u32_set_window_pos`: the WM_GETMINMAXINFO answer kept
   for the placement belongs to one call; a nested SetWindowPos starts
   without it and gives the outer call its own answer back. Regression:
   `winpos_test.inc` `winpos_track` (a WM_WINDOWPOSCHANGING handler calls
   DefWindowProc, changes its tracking sizes and nests a SetWindowPos; the
   outer placement tells the desktop the outer answer).
4. P2, `system.c`: SM_CXMAXTRACK/SM_CYMAXTRACK are the screen plus 4 and
   twice SM_CXFRAME/SM_CYFRAME (Wine `sysparams.c`), no longer the screen, so
   a framed window whose client area is as wide as the screen keeps it. A
   client area as tall as the screen is still held to SM_CYMAXTRACK by the
   caption, as on Windows. Regression: `winpos_track` on an 800x600 and a
   1024x768 screen.
5. P3, `scripts/win32/upper_dlls.py`: `STUB_LAST_ERROR` takes C expressions
   over the arguments; GetWindowTheme passes E_HANDLE for a NULL window and
   keeps the last error for a window (the stub, which imports only
   `w32_shim_stub`, cannot tell other invalid windows apart; Windows answers
   E_HANDLE for them too). `config/wine-upper.json` refreshed
   (`refresh-audit`: that binding's status). Regression:
   `tests/host/win32/wine/test_wine_upper.py`
   `test_uxtheme_stubs_answer_as_windows_without_a_theme` (the generated
   stubs run on the host and report their conventions).

### Last error 120 after the comdlg32 boxes

A temporary trace of every typed W21 failure (one run of the upstream unit
with the once-per-export diagnostic made unconditional, then reverted)
showed what a cancelled Explorer box calls last: comctl32's controls ask
UXTHEME `OpenThemeData`/`OpenThemeDataForDpi` when created and
`GetWindowTheme`/`CloseThemeData` when destroyed, and OLE32/COMBASE ask
kernel32 `FindActCtxSectionGuid` for every class. Each failure set
ERROR_CALL_NOT_IMPLEMENTED, and the last one (`CloseThemeData`) was what
`GetLastError` reported after GetOpenFileNameW/GetSaveFileNameW returned,
so the unit took the W boxes for missing (`filedlg.c:143`/`153`). Windows
does not report a missing implementation there: without an active theme
(CiukiOS has the classic look only) `OpenThemeData` is NULL with
E_PROP_ID_UNSUPPORTED, `GetWindowTheme` NULL with the last error kept, a
NULL HTHEME is E_HANDLE with the last error kept and `IsThemePartDefined`
FALSE with E_HANDLE (Wine's uxtheme and its Windows-checked tests
`dlls/uxtheme/tests/system.c` `test_GetWindowTheme`, `test_OpenThemeData`,
`test_CloseThemeData`); a section lookup without activation context data
fails with ERROR_SXS_KEY_NOT_FOUND (Wine `kernelbase/loader.c`).
Decisions: the UXTHEME W21 stub DLL (`scripts/win32/upper_dlls.py`
`ABSENT_DELAYED`, `STUB_LAST_ERROR`) answers those values through three new
`w32_shim_stub` conventions (`sdk/win32/ntdll/shims.c`: 7 keeps the last
error, 8 E_PROP_ID_UNSUPPORTED, 9 E_HANDLE); `DrawThemeParentBackground` and
`EnableThemeDialogTexture` (no theme handle) keep E_NOTIMPL with error 120;
kernel32 `FindActCtxSectionGuid`/`FindActCtxSectionStringW` set
ERROR_SXS_KEY_NOT_FOUND (`sdk/win32/kernel32/unsupported.c`). The one
diagnostic per export stays, so the stubs remain visible on the serial log.

### Limits

- WM_NCCALCSIZE is sent with the Windows parameters, but USER keeps its own
  frame geometry: a window that answers a different client rectangle is
  not given it.
- A top-level window's ptMaxSize/ptMaxPosition other than the work area are
  not applied: the desktop zooms over the work area, held to the tracking
  sizes it was told (DESK_V3_LIMITS); the desktop protocol has no maximized
  rectangle.
- The desktop's interactive move and size of a top-level window is reported
  per configuration (WM_WINDOWPOSCHANGING ... WM_SIZE), without
  WM_ENTERSIZEMOVE, WM_SIZING/WM_MOVING and WM_EXITSIZEMOVE, which the
  desktop does not send; activation by the desktop is not reported as a
  z-order WM_WINDOWPOSCHANGING.
- MoveWindow with bRepaint FALSE does not use SWP_NOREDRAW (USER's own
  layout code relies on it); with TRUE it still paints at once.
- Creation sends neither WM_GETMINMAXINFO before WM_NCCREATE nor
  WM_NCCALCSIZE before WM_CREATE.

### Evidence

Host evidence on this worktree (not a guest run), each module alone under
`nice -n 19`:

- `python3 -B -m unittest tests.host.win32.user32.test_user32`: 5 tests OK.
  `winpos_test.inc` (`TRACE fx-winpos child|track sizes|states|
  SWP_NOREDRAW|enumeration|top-level|menu bar`, `PASS fx-winpos ...`)
  checks the exact sequences of the position messages for SetWindowPos
  (move, size, both, nothing, stacking, activation), MoveWindow, the
  creation show, ShowWindow hide/show/SW_SHOWNA, maximize, restore,
  minimize, WM_QUERYOPEN and restore to maximized of a child, a child
  created maximized, a WINDOWPOS changed by the window (x clamped,
  SWP_NOMOVE added, cx replaced), a window that answers
  WM_WINDOWPOSCHANGED itself, the tracking sizes of sizable children,
  overlapped windows and popups, SWP_NOREDRAW, EnumThreadWindows and the
  enumeration order, a top-level window whose desktop answers each
  placement (one WM_GETMINMAXINFO per SetWindowPos, maximize and restore
  through the desktop's zoom, user sizing held to the tracking size and
  placed back, the title-button zoom), DrawMenuBar of a wrapped bar and
  MNC_EXECUTE in the menu bar. `mdi_test.inc` (`TRACE fx-mdi review`)
  covers findings 1, 4, 6 and 7. `test_zoom_limits` now lets the fixture
  desktop answer the maximize's placement as `apps/desktop` does and checks
  one WM_WINDOWPOSCHANGED and one WM_SIZE SIZE_MAXIMIZED with the desktop's
  size, and no message when the same configuration comes again (it counted
  a WM_SIZE from a later, separate configuration before).
- Each of the seven review regressions fails with its fix reverted (a
  scratch script applied one reversion at a time and restored the source):
  1 AddressSanitizer SEGV (use after free), 2 `winpos_test.inc` NOREDRAW
  check, 3 posted-click check, 4 `mdi_test.inc` creation SIZE_RESTORED
  check, 5 MNC_EXECUTE check, 6 `mdi_test.inc` wrapped-bar MDICLIENT check,
  7 `mdi_test.inc` WM_MDIGETACTIVE check.
- `CIUKI_COMDLG32_TESTS=<build/win32/upper-conf/tests-pe> python3 -B -m
  unittest tests.host.win32.wine.test_filedlg` (core rebuilt with
  `python3 -B scripts/win32/builtins.py`; conformance PE rebuilt as in
  fx-filedlg, SHA-256 `353bc450…7209`, then deleted): both tests OK; the
  upstream unit with `WINETEST_PLATFORM=wine` gives **283 checks, 11 todo,
  1 failure, 1 skipped, clean exit** (fx-filedlg: 278 checks, 15
  failures). All twelve window-position checks pass (`filedlg.c:399`/`402`
  for test ids 2 to 7 and `510`), as do `143`/`153` (no error 120 after the
  cancelled W boxes); the remaining failure is `1007` (MRU not remembered).
- `tests.host.win32.dialogs.test_dialogs`, `tests.host.win32.input.test_input`,
  `tests.host.win32.ddraw.test_ddraw`, `tests.host.win32.wine.test_wine_upper`,
  `tests.host.win32.test_kernel_loader`, `tests.host.win32.shims.test_shims`,
  `tests.host.win32.test_kernel32`, `tests.host.win32.test_kernel_core`:
  all OK (20, 3, 14, 23 with 1 skipped, 16, 2, 16 and 6 tests); the pinned
  dialog frames did not change. After the review fixes (below) the same list
  with `test_user32` and `test_filedlg` passes again (`test_wine_upper` 24
  tests, 1 skipped; the upstream filedlg unit unchanged: 283 checks, 1
  failure, `1007`). `test_kernel32` checks the
  ERROR_SXS_KEY_NOT_FOUND lookups, `test_shims` the three new stub
  conventions.
- `scripts/win32/wine_upper.py refresh-audit` updated the W21 statuses of
  the 18 changed UXTHEME bindings in `config/wine-upper.json` (and the core-DLL
  hashes it records); decisions and imports are unchanged (the reused-DLL
  audit reproduces them, `test_local_audit_reproduces_decisions`), and
  `wine_upper.py check` passes.
