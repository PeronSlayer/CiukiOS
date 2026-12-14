# fx-xprocwin: USER32 queries and operations on other processes' windows

Directive `docs/directives/fx-xprocwin.md` (in git history). Base `wt/beta-img53L` at `778630a60`, worktree `wt/xprocwin`, host work
only, 2026-11-22. Found by fx-winerecord (`docs/validation/fx-winerecord.md` section 4): WinHelp's caller could not
find WINHLP32's RichEdit pane (`GetDlgItem(main, 0x701)`) nor read its window rectangle, because production USER32
answered these only for its own process's windows.

## 1. Sources

- Windows 98 Resource Kit, chapter 28, "Core System Components" (`wrkc28_8.htm`): "The Windows 98 core components
  and shared DLLs reside in the shared address space between 2 GB and 3 GB. This makes them available to all
  applications"; "Much of the window management code in the User components (small, fast functions) remains
  16-bit". Windows 98 window structures live in USER's heap in that shared arena, so every query reads them for any
  process's window.
- Wine 10.0 (`build/external/wine-10.0`, the pinned source): the server keeps the window tree and attributes for
  every process (`server/window.c`: style, ex_style, id, instance, is_unicode, window and client rectangles,
  z-order; `get_window_children` lists a parent's children). `dlls/win32u/window.c`: `get_win_ptr` returns
  `WND_OTHER_PROCESS`, then `get_window_long_size` reads the server (GWLP_WNDPROC refused with
  `ERROR_ACCESS_DENIED`), `NtUserSetWindowPos` sends `WM_WINE_SETWINDOWPOS` (a notify for `SWP_ASYNCWINDOWPOS`),
  `NtUserShowWindow` answers SW_HIDE of a hidden and SW_SHOW of a visible window at once and sends
  `WM_WINE_SHOWWINDOW` otherwise, `NtUserEnableWindow` sends `WM_WINE_ENABLEWINDOW`, `set_window_long` sends
  `WM_WINE_SETWINDOWLONG` (window procedure refused). `dlls/user32/dialog.c` `GetDlgItem`: the first child with the
  identifier in `WIN_ListChildren` order.
- Microsoft Learn: GetWindowTextA ("If the target window is owned by another process and has a caption,
  GetWindowText retrieves the window caption text"; "To retrieve the text of a control in another process, send a
  WM_GETTEXT message directly"); DestroyWindow ("A thread cannot use DestroyWindow to destroy a window created by a
  different thread"); SetWindowPos (`SWP_ASYNCWINDOWPOS`); PostMessageA; SetForegroundWindow (the foreground-lock
  conditions, section 6). URLs: <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getwindowtexta>,
  <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-destroywindow>,
  <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos>,
  <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow>.

## 2. Model

CiukiOS USER keeps each process's windows in its own table; w32srv's window directory is the window server.

**Record.** `struct w32r_window` (`sdk/win32/include/w32/server.h`) grows from 28 to 80 bytes: after the owner,
`exstyle`, `id`, `instance`, `state` (bit 0 `W32R_WINDOW_UNICODE`), the window and client rectangles (parent client
coordinates, screen coordinates for a top-level window) and `z` (USER's stacking key among siblings). The checkpoint
still keeps only the first 24 bytes; a WINDOW_SET that changes only fields the checkpoint does not keep no longer
arms the 2 s directory commit (`apps/w32srv/directory.c`).

**New directory requests** (next free numbers after `W32R_USER_CLEANUP` 0x10a; no syscall, kernel ABI or desktop
opcode added; `abi.h` untouched):

| Op | Number | Meaning |
| --- | --- | --- |
| `W32R_WINDOW_PLACE` | 0x10b | owner only: 1..1638 `struct w32r_window_place` (hwnd, both rectangles, z), all or none (87 malformed, 1400 unknown, 5 another process's window); never a checkpoint |
| `W32R_WINDOW_CHILDREN` | 0x10c | a parent's children (0: top-level windows in directory order; 0xfffffffd: HWND_MESSAGE's), topmost first then by z; flags bit 0: every descendant depth first (at most 64 levels); each entry record + title + class name; `index` pages, reply `type` = total, `count` = entries |

**Publication** (`sdk/win32/user32/runtime.c`). `record_of` builds the whole record; `sync_now` sends WINDOW_SET when
an identity field (parent, class, style, owner, extended style, identifier, instance, procedure kind) or the title
changes, carrying the current geometry. Geometry alone is never sent inside a placement (fx-claude-w32ui 2.2: a drag
made one synchronous w32srv round trip per pointer motion; `idle_test.inc test_placement_directory_traffic` keeps
guarding it). Every placement and restacking reaches `u32_display_cache`, which marks the geometry; one
`W32R_WINDOW_PLACE` request then carries every changed window of the process:

- for placements the program made itself (not inside a desktop event): before its next message to a thread of
  another process and before its next reply to a sent message (`u32_message`). A program that moves its window in a
  sent message, as WINHLP32 does for WinHelp's `HELP_SETWINPOS`, has moved it in the window server when the caller's
  SendMessage returns;
- at the thread's idle point (an empty PeekMessage, a message wait) once the geometry has been still for 50 ms or has
  waited 500 ms; the message wait is bounded until then. A desktop drag (DESK_CONFIGURE per motion, handled with
  `u32_geometry_lazy` set in `desktop.c event_dispatch`) costs no request while the pointer keeps moving and at most
  two a second, plus one when it stops.

State bits USER changes without a placement (EnableWindow, SetWindowLong, button/edit style messages) are marked the
same way. The text of a password edit control (`EDIT` with `ES_PASSWORD`) is published as an empty string.

**Queries** (`sdk/win32/user32/foreign.c`, `windows.c`, `dialog.c`, `upper.c`, `unicode.c`): GetWindowRect,
GetClientRect, ClientToScreen, ScreenToClient (MapWindowPoints through them), GetWindowPlacement, GetWindowLong/W
(GWL_STYLE, EXSTYLE, ID, HINSTANCE, HWNDPARENT; GWL_WNDPROC, GWL_USERDATA and the extra bytes refused with
`ERROR_ACCESS_DENIED`, the directive's "window procedure and instance data"), GetDlgItem, GetDlgCtrlID, GetParent (a
pop-up's owner, as for local windows), GetAncestor, IsWindowUnicode, and over `W32R_WINDOW_CHILDREN`: EnumWindows,
EnumThreadWindows, EnumChildWindows (depth first), FindWindow(Ex), GetTopWindow, GetWindow (siblings and first child
of another process's windows). One request lists a whole level (EnumWindows and FindWindowEx made one request per
directory entry before). This process's own windows keep USER's own order, text and class in those lists.
GetWindowText of another process's window reads the published text without a message (Microsoft Learn, Wine
`get_server_window_text`); WM_GETTEXT reaches a control through the kernel's send copy.

**Operations.** SetWindowPos/MoveWindow/BringWindowToTop: a `WM_COPYDATA` request with USER's private marker
`0x53505743` ("CWPS") carrying the WINDOWPOS fields, which the kernel copies (it copies a payload only for
WM_SETTEXT, WM_GETTEXT and WM_COPYDATA, `src/kernel/proc/win32/message.c pointer_message`); the receiving USER takes
it before hooks and window procedures (as `dde.c` raw DDE packets) and calls SetWindowPos as the window's thread.
`SWP_ASYNCWINDOWPOS`: started, not waited for, the answer collected from the caller's message loop
(`u32_send_detached`). ShowWindow, EnableWindow and SetWindowLong: private messages `U32_SHOWWINDOW` 0x7ffffffd,
`U32_ENABLE` 0x7ffffffc, `U32_SETLONG` 0x7ffffffb (below the existing `U32_FOREGROUND` 0x7ffffffe and `U32_DESTROY`
0x7fffffff; no pointer, so a notify may carry them). The receiver refuses a window-procedure or instance-data index
again. DestroyWindow of another process's window: `ERROR_ACCESS_DENIED`. ShowWindowAsync stays a typed stub:
Windows 98 exports but does not implement it (fx-gap61 w32r4).

**Access rules.** The kernel's: a message to a thread of another credential is refused (`ERROR_ACCESS_DENIED`,
`message.c security_same`), the kernel's copy rules apply to every request. The directory serves one logon session:
w32srv admits only processes of its own credential (`apps/w32srv/main.c peer_admitted`); the logon and credential
UI are native programs, never Win32 windows, so no query reaches them. UIPI does not exist on Windows 98.

## 3. H1 (test harness, never in an image)

`tests/host/win32/installers/h1_game.c` queued a PostMessage to a thread of another adapter process in its own main
queue, where nothing ever took it. It now relays it as the kernel queues it (`host_services.py SendRelay`, request
kind 7, ops POST 7 and FETCH 8 after fx-winerecord's 1..6): the kernel's refusals (1444, 87 for a pointer message,
1159 for a string message with a string), the receiver's PENDING reply counts the posted messages, its process moves
them into the receiving thread's queue in order, a dead process's queue is dropped.

## 4. Tests

See section 5 for the runs.

- `tests/host/win32/registry_test.c window_tree` (`test_registry.test_fx_xprocwin_window_tree`): CHILDREN order
  (topmost, z), depth first, top-level directory order, class names, paging of 604 children with 200-byte titles;
  PLACE owner-only, all or none, refusals, no checkpoint; WINDOW_SET of unkept fields without checkpoint.
- `tests/host/win32/user32/xprocwin_test.inc` (production USER over the production kernel queues and w32srv; the
  second kernel process owns the foreign windows): queries; the sending half of each request (payload and message
  as the kernel delivers them); the receiving half (another process's requests run on the window's thread,
  malformed and window-procedure requests change nothing); publication (no round trip in a move or enable, one PLACE
  before a message to another process or a reply, a 20-motion desktop drag sends nothing while moving and one PLACE
  at the idle point, password edit text).
- `tests/host/win32/installers/test_xprocwin.py`: the authored two-process PE
  `tests/win32/fixtures/xprocwin/xprocwin.c` on the H1 adapter, 37 checks against the target's own answers.
- `test_host_services.SendRelayTests.test_posted_messages_fetched_in_order`.
- `tests.host.win32.wine.test_help_deployment.test_whole_viewers_on_confined_runtime`: the WinHelp half passes.

## 5. Results (host, this worktree, one suite at a time, `nice -n 19`, final code)

Core PEs built in the worktree (`scripts/win32/builtins.py`), the Help candidate rebuilt against the merge base's
glue (`wine_help.py cached-build`), `wine_upper.py check`: the audit equals the record, 33 core-DLL hashes refreshed
(the core PEs embed absolute source paths, for example Wine heap.c's critical-section names, so these hashes follow
the checkout path; the canonical build refreshes them again).

| Suite | Result |
| --- | --- |
| `user32.test_user32` (6), `test_resource_strings`, `test_gl_lease_patterns` | OK; gl-lease first failed to link (its `display.c` stub set lacked `u32_geometry_touch`), stub added, rerun OK |
| `dialogs.test_dialogs` 40, `proc.test_w32srv` 2, `security.test_win32_broker` 6, `win32.test_registry` 26, `input.test_input` 5 | OK |
| `installers.test_host_services` 31 (with the post relay), `test_xprocwin` 1 (37 checks) | OK |
| `wine.test_help_deployment` 8 | 7 OK; `test_whole_viewers_on_confined_runtime`: `PASS whole Wine WinHelp HLP RichEdit macro effects contents keyword positioning popup`, then `FAIL real CHM viewer window` (section 6) |
| `wine.test_wine_help`, `test_help_render` (8); `test_upper_dlls`, `test_cached_upper`, `test_fd31_tree`, `test_installer_ui`, `test_filedlg`, `test_folder_options_patch`, `test_crypt_modules`, `test_h1_alertable`, `test_w32a_controls` (54); `test_wine_upper` 26 | OK, no skip |
| installers: `test_installers_tier`, `test_protocol`, `test_amendment6`, `test_flow_fixtures`, `test_h1_threads`, `test_dlgthread`, `test_shellreboot`, `test_ikernel`, `test_nsis_gui` (67); `test_installers`, `test_installer_media`, `test_census_shell`, `test_census_wait` (75) | OK |
| `test_quake3`, `test_titles`, `test_worms`, `test_is5boot`, `test_halflife`, `test_hlfix`, `test_dxredist`, `test_census_media` (105) | OK, 17 environment skips (original CDs not mounted, opt-in runs) |
| `scripts/test/host_kernel_tests.sh --abi` | PASS, 4819 contract checks |
| `test_render3d` `test_owner` (compiles the edited `render3d_cds_bridge.c`) | OK |

A/B: the same two-process fixture in an export of the base commit (its own USER32, w32srv and H1, only the test and
fixture copied in) stops at check 4, `GetDlgItem across processes`; with this change all 37 checks pass.

## 6. Not done here

- The CHM half of the whole-viewer case (`FAIL real CHM viewer window`): HHCTRL's body view
  (`sdk/win32/help/help_browser.c`) spawns the native `/Programs/netsurf` with two native channel pairs and paints
  its shared surfaces (`CIUKI_SYS_CHANNEL_PAIR`, `CIUKI_SYS_SPAWN`, `CHANNEL_SEND/RECV` with descriptors,
  `SURFACE_CREATE/INFO/MAP`, `KILL`, `WAITPID`). H1 runs PE processes only; it would need a native-process runtime
  (those calls from a PE, a host NetSurf build of the `ciuki` frontend speaking the help channel and store
  protocols, descriptor passing and shared memory). Not contained in this directive.
- The foreground lock (SetForegroundWindow's conditions on Windows 98 and later: the caller is the foreground
  process, was started by it, received the last input, no foreground window, or the lock time-out expired;
  otherwise the taskbar button flashes). The cross-process path keeps fx-wormsauto's behaviour, as Wine 10.0 does
  (no lock); SetWindowPos without SWP_NOACTIVATE from another process activates the window the same way.
- GetClassLong of another process's window still fails with 1400 (not in the directive's list).
- WM_GETTEXT sent by another process to a password edit control is answered (Windows 98 behaviour); USER cannot
  tell the sender's process (the kernel's GET does not report it).
- Geometry from a desktop event reaches another process up to 50 ms after it stops changing (500 ms during a
  continuous drag); Windows answers at once.

## 7. Round 2: lead decisions of 2026-11-22 13:55

Decisions 3 (WM_GETTEXT to another process's password edit is answered, as on Windows 98) and 4 (desktop-event
geometry published 50 ms after it settles, 500 ms during a drag) were accepted as they are; decision 6 moves the CHM
half to its own directive. Decisions 1, 2 and 5 are implemented here.

### 7.1 Sources

- Microsoft Learn, SetForegroundWindow (Remarks), <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow>:
  a process can set the foreground window only if all of: "The foreground process has not disabled calls to
  SetForegroundWindow by a previous call to the LockSetForegroundWindow function", "No menus are active"; and at least
  one of: "The foreground lock time-out has expired", "The calling process is the foreground process", "The calling
  process was started by the foreground process", "There is currently no foreground window, and thus no foreground
  process", "The calling process received the last input event", "Either the foreground process or the calling
  process is being debugged". "An application cannot force a window to the foreground while the user is working with
  another window. Instead, Windows flashes the taskbar button of the window to notify the user." Return value zero
  when the window was not brought to the foreground.
- Microsoft Learn, LockSetForegroundWindow, <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-locksetforegroundwindow>:
  LSFW_LOCK 1, LSFW_UNLOCK 2; "The foreground process can call the LockSetForegroundWindow function to disable calls
  to the SetForegroundWindow function"; "The system automatically enables calls to SetForegroundWindow if the user
  presses the ALT key or takes some action that causes the system itself to change the foreground window (for
  example, clicking a background window)."
- Microsoft Learn, AllowSetForegroundWindow, <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-allowsetforegroundwindow>:
  ASFW_ANY enables all processes; "The function will fail if the calling process cannot set the foreground window";
  the process "loses the ability to set the foreground window the next time that either the user generates input,
  unless the input is directed at that process, or the next time a process calls AllowSetForegroundWindow, unless the
  same process is specified".
- Microsoft Learn, SystemParametersInfo, <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa>:
  SPI_GETFOREGROUNDLOCKTIMEOUT 0x2000 / SET 0x2001 ("the amount of time following user input, in milliseconds,
  during which the system will not allow applications to force themselves into the foreground", value in pvParam),
  SPI_GETFOREGROUNDFLASHCOUNT 0x2004 / SET 0x2005 ("the number of times SetForegroundWindow will flash the taskbar
  button when rejecting a foreground switch request").
- Windows 2000 Registry Reference, ForegroundLockTimeout (HKCU\Control Panel\Desktop, REG_DWORD, default 200000 ms),
  <https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc957208(v=technet.10)>,
  and ForegroundFlashCount (default 3); Microsoft KB 886217 (setting the time-out to 0 removes the lock).
- Raymond Chen, The Old New Thing, "Foreground activation permission is like love: You can't steal it, it has to be
  given to you" (2009-02-20), <https://devblogs.microsoft.com/oldnewthing/20090220-00/?p=19083>: a program the user
  just launched has permission to take the foreground; AllowSetForegroundWindow hands the permission on.
- `config/win98-exports.json` (the export directory of Windows 98 SE's USER32.DLL): neither LockSetForegroundWindow
  nor AllowSetForegroundWindow is exported there (both are Windows 2000/Me exports); the lead's decision adds them.
- Wine 10.0 (`build/external/wine-10.0`): `dlls/user32/win.c` LockSetForegroundWindow and AllowSetForegroundWindow
  are stubs returning TRUE ("If Win98/2000 style SetForegroundWindow behavior is implemented, then fix this
  function"); `dlls/win32u/sysparams.c` keeps FOREGROUNDLOCKTIMEOUT (default 0) and FOREGROUNDFLASHCOUNT (3) with
  a FIXME that setting the time-out "should check that the calling thread is able to change the foreground window";
  `dlls/win32u/window.c` get_window_long_size and set_window_long for WND_OTHER_PROCESS (GWLP_USERDATA and the extra
  bytes from the server's copy, WM_WINE_SETWINDOWLONG to the owning thread, GWLP_WNDPROC refused);
  `dlls/win32u/class.c` get_class_long_size for OBJ_OTHER_PROCESS (style, extra sizes, module, atom and the class
  extra bytes answered; brush, cursor, icons, procedure and menu name refused with ERROR_INVALID_HANDLE);
  `get_last_active_popup` (the server's `last_active`, `server/window.c` sets it for the activated window and each
  owner); `dlls/user32/dialog.c` DIALOG_GetNextTabItem (GetWindow/GetWindowLong answer for any process);
  `window_from_point` (another thread's window is not asked WM_NCHITTEST).
- ReactOS `win32ss/user/ntuser/focus.c` (CanForceFG, IntLockSetForegroundWindow, IntAllowSetForegroundWindow): the
  NT model of the same rules (one lock holder that must itself be able to set the foreground).
- Windows 98 Resource Kit (`build/rskt`): no description of the foreground lock (searched for "foreground").

### 7.2 Foreground lock (decision 1)

The desktop owns the foreground, so it decides every activation a program asks for: `DESK_V3_ACTIVATE` with focus
(USER32's SetForegroundWindow, SetActiveWindow, ShowWindow and SetWindowPos without SWP_NOACTIVATE all end there),
and a new top-level window shown active (v2 `CREATE_WINDOW`, v3 `CREATE`). The desktop's own actions (a click, the
taskbar, Alt+Tab, the next window after a close, End Task, the session's end) are the system's and are not checked.
`apps/desktop/client.c` `desk_fg_allowed`:

- all of: no other running process holds the lock; no shell menu is open (`menu_open`, `sh.levels`), unless the
  process holds a launch grant: a program the user has just started still ends menu mode, as fx-t31-ui decided
  (Windows cancels menu mode when another window is activated, WM_CANCELMODE);
- one of: no foreground window (no window has the focus and there is no shell); the caller is the foreground
  process (the focused window's; the desktop's own windows, menus and shell are pid 0); it received the last key or
  button press (`input.c` `route`: presses only, not releases or repeats); the lock time-out (default 200000 ms,
  `d->fg.timeout_ms`) has passed since the last input of any kind, or no input has come yet; an AllowSetForegroundWindow
  of it (or ASFW_ANY) with no press since aimed at another process; the desktop asked it to close (its "Save
  changes?" prompt); a launch grant; its kernel parent chain (`ciuki_proc_list`) reaches the foreground process,
  the process of the last press or a process holding a launch grant; or its creator has ended (its parent is the
  supervisor) and it started after the last press, whose process has ended too (an AutoPlay menu that starts Setup
  and exits: Windows decides at creation).
- Launch grants (the process was started by the foreground process): every launch the shell makes (Start menu,
  Run, Games, a shortcut or document, shell-open including the self-test's, AutoPlay, the Startup group, the console
  bridge's START), as Explorer's ShellExecute on Windows, and a program's launch request when that program may set
  the foreground itself (a self-test or Task Manager request always; a request the desktop makes without naming the
  program, File > Send's mail program, too). Native and DOS launches carry the grant on the client slot the desktop makes for
  them (`launch_bind`, `fg_grant_ns`), and on their PID once it is known (`task_launch`, `desk_launch_completed`); Win32 launches when the launch worker learns the PID from shell-launch
  (`win32_native.c` `foreground_record`, read through `d->launch_pid_granted`). A grant ends with the next press
  aimed at another process (AllowSetForegroundWindow's rule). AutoPlay and Startup windows keep their own
  presentation rule (`desk_autoplay_present_blocked`, fx-welcomefocus/fx-instfocus) for their activations; Task
  Scheduler launches get no grant (Windows 98's Task Scheduler is a background process).
- Refused: an activation request answers `-EACCES` (USER32: SetForegroundWindow returns FALSE with the last error
  untouched; SetActiveWindow returns NULL); a new window is placed below the foreground one (`desk_background`).
  Either way the window's task button (its root owner's) flashes ForegroundFlashCount times and stays highlighted
  until the window is activated (`desk_notice_attention`, now counted by `d->fg.flash_count`). A line
  `[desktop] foreground refused pid=... why=activate|create ...` goes to the desktop log.
- Unlock: an Alt press, or a press after which the focus changed (the user switched windows), clears the lock; a
  lock whose holder has no connection left is ignored and dropped.
- `DESK_V3_FOREGROUND` (131, `apps/desktop/protocol.h`): LockSetForegroundWindow (1/2), AllowSetForegroundWindow (3),
  SPI_SETFOREGROUNDLOCKTIMEOUT (4, needs the right to set the foreground), SPI_SETFOREGROUNDFLASHCOUNT (5), query (6),
  and SetForegroundWindow of another process's window (7: the caller's right is checked; granted, the target process
  may activate now and its thread performs the activation as in fx-wormsauto; refused, the target's button flashes
  and nothing is sent to it). The desktop answers its state (time-out, flash count, lock held) before every RESULT.
  SPIF_UPDATEINIFILE keeps the values in desktop.cfg (`foreground_lock_timeout`, `foreground_flash_count`, written
  only when set); Windows keeps them as HKCU\Control Panel\Desktop values.
- USER32 (`sdk/win32/user32/input.c`): LockSetForegroundWindow (other codes: ERROR_INVALID_PARAMETER),
  AllowSetForegroundWindow, SystemParametersInfoA/W 0x2000/0x2001/0x2004/0x2005 (SPIF_SENDCHANGE sends
  WM_SETTINGCHANGE to the process's top-level windows), SetForegroundWindow as above.

### 7.3 Instance data across processes (decision 2)

GetWindowLong/SetWindowLong of GWL_USERDATA and of an extra-byte offset (a dialog's DWL_ values included) of another
process's window are answered, as Windows 98 (shared USER heap) and Wine do. Wine's server keeps a copy of the user
data and extra bytes; CiukiOS USER keeps them in the owning process (cbWndExtra may reach 4096 bytes), so the
window's record publishes only the extra-byte count (`state` bits 16..31, `W32R_WINDOW_EXTRA_SHIFT`, no layout
change), the caller checks the offset against it (ERROR_INVALID_INDEX without a request) and asks the window's
thread (`U32_GETLONG` 0x7ffffffa, below `U32_SETLONG`). Windows never waits for these reads; here the wait is bounded
(`U32_OWNER_WAIT_MS`, 500 ms: this USER32 accepts SMTO_ABORTIFHUNG but does not implement it), after which the call
returns 0 with ERROR_TIMEOUT.
Setting goes to the window's thread as before (`U32_SETLONG`). The window procedure stays refused (ERROR_ACCESS_DENIED),
and the receiving thread refuses it again.

### 7.4 GetClassLong, GetLastActivePopup, GetNextDlgTabItem, WindowFromPoint (decision 5)

- GetClassLong(A/W) of another process's window: GCW_ATOM and GCL_CBWNDEXTRA from the record; GCL_STYLE,
  GCL_CBCLSEXTRA, GCL_HMODULE and the class extra bytes (checked against GCL_CBCLSEXTRA) from the window's thread
  (`U32_GETLONG`, lParam 1); the brush, cursor, icons, window procedure and menu name are handles or addresses of the
  owning process: ERROR_INVALID_HANDLE, as in Wine.
- GetLastActivePopup: USER now records the last active window of each owner chain when a window is activated
  (Wine's `last_active`). For another process's window the window server answers without asking its thread: the
  visible pop-up it owns that is highest in its process's stacking order (an activated window comes to the top), so
  a single-instance check (FindWindow, GetLastActivePopup, SetForegroundWindow) never waits for a busy owner.
- GetNextDlgTabItem of another process's dialog: its controls and styles from the window server in stacking order,
  WS_EX_CONTROLPARENT containers flattened, disabled or hidden controls skipped, as for a local dialog.
- WindowFromPoint: which process's window is on top at a point only the desktop knows (each USER's z values are its
  own), so USER asks it (`DESK_V3_WINDOW_AT` 132: the Win32 HWND and process of the topmost visible window whose
  frame holds the point). Below another process's top-level window the window server's visible, enabled children
  answer, descending while the point is in the parent's client area; another thread's window is not asked
  WM_NCHITTEST (as in Wine). This process's own windows, a point over the taskbar, the desktop or a native window,
  and a desktop that does not answer keep the local search. USER asks only when it already has a desktop connection,
  not when the point is over this process's foreground window (the foreground window is above every other process's
  window but a topmost one; a game asking every frame costs no round trip), and not when no other process's visible
  top-level window covers the point (window-server records, kept 250 ms per point). The last condition came from the
  installer census: Delphi's `TApplication.Idle` (DoMouseIdle, FindDragTarget) calls WindowFromPoint after every
  message batch; with a desktop request there each time, Inno Setup 2 to 5 (Delphi programs) kept repainting about
  once a second and the H1 census never found their wizard still, so the four families stopped at their second page
  (an A/B with the request disabled pressed 8 answers in 45 s instead of 2; with the covering check, 8 and no
  request).

### 7.5 Tests

- `tests/host/desktop/v3_test.c` `xprocwin_foreground_lock` (production desktop): the protocol in both directions;
  refusal with `-EACCES` and ForegroundFlashCount flashes; a new window behind the foreground; the foreground
  process and the last input's process; the time-out; AllowSetForegroundWindow (rights, unknown process, expiry,
  ASFW_ANY); the parent chain; LockSetForegroundWindow (holder only, other process cannot unlock, Alt unlocks, a gone
  holder no longer counts); launch grants for Run, the Start menu, Games and the console bridge, none for the Task
  Scheduler, expiry at a press elsewhere, a foreground and a background program's request, a queued launch, a
  granted process's child; the orphan rule (creator ended after the press; not before it; not while the presser
  runs); menus; DESK_FG_FOR; SPI time-out and flash count (rights, clamp, persistence) and the desktop.cfg round trip.
- `tests/host/desktop/window_model_test.c`: its fake launcher sets the slot grant as `launch_bind` does, and the
  rows run with ForegroundLockTimeout 0 (they check drawing; v3_test checks the policy).
- `tests/host/win32/user32/xprocwin_test.inc` `test_xprocwin_round2` and `test_xprocwin_receiver_round2`: the USER32
  requests and refusals of decision 1, both halves of decisions 2 and 5, WindowFromPoint with the desktop's answer.
- `tests/win32/fixtures/xprocwin/xprocwin.c` (two real H1 processes, 46 checks, 9 new): GWL_USERDATA get and set,
  an extra-byte offset and one past the end, GetClassLong (atom, style, extra sizes, class extra bytes, GCL_HICON
  refused), GetNextDlgTabItem against the target's own answers (with a WS_EX_CONTROLPARENT panel),
  GetLastActivePopup, SetForegroundWindow of the other process's window. H1 gives each process its own fake
  desktop, so the lock and WindowFromPoint's stacking are not exercised there.

## 8. Round 3: lead decisions of 2026-11-23 01:20

Decisions 1 (LockSetForegroundWindow and AllowSetForegroundWindow stay), 2 (a program the user has just launched may
activate over an open Start menu; Task Scheduler launches get no foreground right) and 5 (the 500 ms bound for
another process's instance data stays) confirm round 2 as it is. Decision 7 is the lead's merge. Decisions 3, 4 and 6
are implemented here; section 8.6 lists the runs (decision 8).

### 8.1 Sources

- Microsoft Learn, SetActiveWindow, <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setactivewindow>:
  "activates a window, but not if the application is in the background. The window will be brought into the
  foreground (top of Z-Order) if its application is in the foreground when the system activates the window"; "If the
  window identified by the hWnd parameter was created by the calling thread, the active window status of the calling
  thread is set to hWnd"; the return value is the previously active window.
- Microsoft Learn, ChildWindowFromPoint, ChildWindowFromPointEx, RealChildWindowFromPoint
  (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-childwindowfrompointex>,
  `...-childwindowfrompoint`, `...-realchildwindowfrompoint`): the point in the parent's client coordinates; only
  immediate children; CWP_ALL 0, CWP_SKIPINVISIBLE 1, CWP_SKIPDISABLED 2, CWP_SKIPTRANSPARENT 4; "the first child
  window that contains the point and meets the criteria", the parent when none does, NULL outside the parent;
  ChildWindowFromPoint returns hidden and disabled children too; RealChildWindowFromPoint "returns the child window
  behind a groupbox".
- Microsoft Learn, GetNextDlgGroupItem, <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getnextdlggroupitem>:
  a group starts at a WS_GROUP control; NULL hCtl starts at the last (or first) control; visible, enabled controls;
  WS_EX_CONTROLPARENT children are searched.
- Microsoft Learn, TrackPopupMenu (Remarks): for a notification-area menu "the current window must be the foreground
  window before the application calls TrackPopupMenu" — a menu is tracked by the foreground program.
- Microsoft Learn, SystemParametersInfo: SPIF_UPDATEINIFILE "Writes the new system-wide parameter setting to the user
  profile". Windows 98 Resource Kit, chapter 31 "Windows 98 Registry", "Administrating with the Registry"
  (`build/rskt/wrkc31_3.htm`), Table 31.8: the Win.ini [desktop] and [Windows] entries live in HKEY_CURRENT_USER
  under `\Control Panel\Desktop`; the Windows 2000 Registry Reference (section 7.1) names ForegroundLockTimeout and
  ForegroundFlashCount there (REG_DWORD, 200000 and 3). The Resource Kit does not describe the foreground lock or
  SetActiveWindow (searched for "foreground", "ForegroundLockTimeout", "SetActiveWindow").
- ReactOS `win32ss/user/ntuser/focus.c`
  (<https://raw.githubusercontent.com/reactos/reactos/master/win32ss/user/ntuser/focus.c>): `IsFGLocked` is
  `gppiLockSFW || guSFWLockCount`, the count declared "Rule #8, No menus are active"; while it is locked only
  `gppiInputProvider` passes in `co_IntSetForegroundAndFocusWindow`. A window of the caller's own queue that may not
  take the foreground still becomes the queue's active window (`co_IntSetActiveWindow`: `spwndActive`, WM_NCACTIVATE,
  WM_ACTIVATE, the focus), and `co_IntSendActivateMessages` sends WM_NCACTIVATE with
  `Window == gpqForeground->spwndActive`, FALSE for a background queue. `IntUserSetActiveWindow` passes bFlash TRUE
  (the flash itself is a FIXME there). `guSFWLockCount` was searched for in ReactOS `menu.c` (MENU_InitTracking,
  MENU_TrackMenu, IntTrackPopupMenuEx) and not found there: in ReactOS the rule is declared, apparently not wired.
- Wine 10.0: `dlls/win32u/input.c set_active_window` (WM_NCACTIVATE with `hwnd == NtUserGetForegroundWindow()`,
  WM_ACTIVATEAPP only when the active thread changes); `dlls/win32u/window.c NtUserChildWindowFromPointEx` (any
  process's children from the server, PtInRect on the parent's client rectangle, the style and WS_EX_TRANSPARENT
  filters) and `NtUserRealChildWindowFromPoint` (CWP_SKIPTRANSPARENT | CWP_SKIPINVISIBLE);
  `dlls/user32/dialog.c GetNextDlgGroupItem`.

### 8.2 Decision 3: the SPI values in HKCU\Control Panel\Desktop

`apps/desktop/foreground_settings.h` (header-only, on `explorer_settings.h`'s registry client) reads and writes
ForegroundLockTimeout and ForegroundFlashCount as REG_DWORD; read values are clamped to the desktop's ranges
(0x7fffffff ms, 1000), a value of another shape is no value. The desktop (`desktop.c fg_registry_service`, one
`cp_job` at a time, never on the frame thread, `desk_w32_exchange`):

- SPI_SETFOREGROUNDLOCKTIMEOUT / SPI_SETFOREGROUNDFLASHCOUNT with SPIF_UPDATEINIFILE mark the value
  (`struct desk_fg registry_dirty`) besides desktop.cfg; the job writes it. A failed write is marked again and
  retried after 2 s.
- At logon (`settings_load`) the user's hive is read once the Win32 service answers (an unreachable registry is
  tried again every 2 s, 30 times): a value there is the user's (Windows reads these values at logon) and desktop.cfg
  follows it; a value only desktop.cfg holds (saved by round 2) is written to the hive. A value set meanwhile wins.
- The shutdown waits for a running job (`shutdown_wait`).

### 8.3 Decision 4: a refused SetActiveWindow

The desktop still decides the foreground (round 2); when it answers -EACCES, `SetActiveWindow` now activates the
window within its thread (`sdk/win32/user32/input.c u32_activate_background`): WH_CBT HCBT_ACTIVATE, the previous
active window's WM_NCACTIVATE(FALSE) and WM_ACTIVATE(WA_INACTIVE), the window's WM_NCACTIVATE(FALSE) and
WM_ACTIVATE(WA_ACTIVE), the thread's focus moves into it, GetLastActivePopup follows; nothing reaches the desktop,
the foreground window and WM_ACTIVATEAPP do not change, and the call returns the previously active window with the
last error untouched. When the desktop later activates that window (the user switches to the program), the caption
is drawn active (WM_NCACTIVATE TRUE, `u32_thread.active_background`). Other failures keep returning NULL. ShowWindow
and SetWindowPos activate through SetActiveWindow, so a background program's new window is its thread's active
window too, as on Windows; the taskbar button flashes as before (ReactOS passes bFlash for this path).

### 8.4 Decision 6: the remaining gaps

- **A background program's shell-open or Win32 launch request.** The requester's right is decided when it asks
  (`client.c desk_fg_request_grants`, `desk_fg_client_may`) and travels with the request: `struct
  desk_launch_request.fg_denied`; the launch worker's queue (`desktop.c links_worker.requested_fg/completed_fg` for
  shell-open, record and shortcut launches, Install and File > Send); the Win32 launcher's origin
  (`DESK_LAUNCH_NO_FOREGROUND`, stripped by `win32_native.c desk_w32_launch_origin`): a PE started for a refused
  requester is not recorded as a launch grant, a queued native or DOS launch completes with `fg_denied`. v3 requests
  now decide it too (DESK_V3_LAUNCH: ShellExecute of a folder, Telegram's shell-open, NetSurf's new window, the Help
  viewer). The shell's own launches, Run, the console bridge and the self-test keep their grant.
- **Programs' own Win32 menus count as "menus active".** USER32 reports its menu loop (`menu.c run`, menu bar,
  system menu, TrackPopupMenu) with `DESK_V3_FOREGROUND` action `DESK_FG_MENU` 8 (value 1/0, the owner window),
  without waiting for the answer. The desktop keeps it on the connection (`desk_client.fg_menu_hwnd`; a dropped
  connection drops it) and `desk_fg_menus_active` refuses every other process while the menu's program holds the
  focus (Windows tracks menus in the foreground thread). The menu's own process, and a program the user has just
  launched (fx-t31-ui), are not refused.
- **WindowFromPoint with the display scale.** Win32 screen units equal the desktop's pixels inside a window's
  content (DESK_CONFIGURE gives USER the content origin), but USER frames a captioned top-level window with Windows'
  default 3-pixel border and 24-pixel caption (`windows.c u32_frame`) while the desktop draws the appearance's frame,
  scaled with its DPI (`theme.h DESK_FRAME_BORDER`, `DESK_FRAME_TITLE`; at 120 DPI 30 pixels of caption). The
  desktop now answers DESK_V3_WINDOW_AT from the Win32 rectangles (`input.c desk_win32_window_at`: the content grown
  by `DESK_V3_WIN32_BORDER`/`_CAPTION`; pop-ups keep their exact frame, other windows the desktop's frame, the
  shell's areas answer nothing), so a point in the desktop's scaled frame outside GetWindowRect no longer names the
  window. The desktop's own hit test (clicks, resizing) is unchanged.
- **ChildWindowFromPoint(Ex), RealChildWindowFromPoint, GetNextDlgGroupItem across processes.** `foreign.c
  u32_foreign_child_at` (the parent's client rectangle from its record, its children from W32R_WINDOW_CHILDREN top of
  the stacking order first, the CWP_ filters on the published style and WS_EX_TRANSPARENT) answers for another
  process's parent (`upper.c child_at`; RealChildWindowFromPoint goes through ChildWindowFromPointEx);
  `dialog.c foreign_group_item` applies the local group rule to the window server's flattened controls and styles.

### 8.5 Tests

- `tests/host/desktop/v3_test.c xprocwin_round3` (production desktop): DESK_FG_MENU parsing; a program's menu
  refuses another process after the lock time-out expired, not the menu's own process nor a launched one, stops
  counting when its program loses the focus or its menu closes, dies with the connection; `fg_denied` and
  `desk_fg_client_may`; DESK_V3_LAUNCH "files" from a background and a foreground Win32 window (no grant / grant);
  Telegram's shell-open records the requester's right at the queue; WINDOW_AT at 120 DPI (content, Win32 caption
  row, the desktop's scaled frame above it answers nothing while `desk_hit` keeps it, right edge) and at 96 DPI;
  SPIF_UPDATEINIFILE marks both registry values (round-2 section).
- `tests/host/desktop/win32_native_lifecycle_test.c xprocwin_no_foreground`: a PE launched with
  `DESK_LAUNCH_NO_FOREGROUND` records no grant, the shell's launch does, the Task Scheduler's does not, the origin
  reaches neither side with the flag; a queued native launch completes with `fg_denied`.
- `tests/host/desktop/shell_launch_test.c`: the launch worker's queue keeps `requested_fg`; File > Send with and
  without the right.
- `tests/host/desktop/explorer_settings_test.c foreground` (`test_settings_save2.test_foreground_registry_store`,
  real w32srv registry model): read with nothing stored, write masks, REG_DWORD values, clamps, a REG_SZ value
  ignored, a deleted value, an unreachable registry (-EPIPE) and a refused key (-EACCES).
- `tests/host/win32/user32/xprocwin_test.inc test_xprocwin_round3`: refused SetActiveWindow (message order, focus,
  no WM_ACTIVATEAPP, return value and last error, a second call, another error), the later activation's
  WM_NCACTIVATE(TRUE); the menu loop's two DESK_FG_MENU notices; ChildWindowFromPoint(Ex) with every CWP_ filter,
  RealChildWindowFromPoint behind a WS_EX_TRANSPARENT group, outside the client area, GetNextDlgGroupItem (wrap,
  disabled control, single-control group, NULL start both ways) of another process's dialog.
- `tests/win32/fixtures/xprocwin/xprocwin.c` (two real H1 processes, 49 checks, 3 new): ChildWindowFromPointEx with
  all eight flag combinations and RealChildWindowFromPoint at eight points, CWP_SKIPDISABLED on a control the caller
  disabled, and GetNextDlgGroupItem both ways from every control, each against the target's own answer.

### 8.6 Results (host, this worktree, one suite at a time, `nice -n 19`, final code)

Core PEs rebuilt in the worktree (`scripts/win32/builtins.py`), the Help candidate rebuilt
(`wine_help.py cached-build`: it embeds `apps/desktop/protocol.c`); `config/wine-upper.json` unchanged.

| Suite | Result |
| --- | --- |
| i686 `ciuki-cc -O2 -Wall -Wextra -Werror` of the 11 touched desktop and USER32 files | OK |
| `scripts/test/host_kernel_tests.sh --abi` | PASS, 4819 contract checks |
| desktop: `test_v3` (round 2 and round 3 lines, goldens unchanged), `test_window_model` (3), `test_desktop` (44, 3 environment skips), `test_win32_adapter` (6), `test_settings_save2` (4) | OK |
| `user32.test_user32`, `test_resource_strings`, `test_gl_lease_patterns` | OK, `TRACE fx-xprocwin round 3` |
| `installers.test_xprocwin` (two H1 processes) | OK, `PASS xprocwin 49 checks` |
| `installers.test_host_services`, `dialogs.test_dialogs`, `proc.test_w32srv`, `security.test_win32_broker`, `win32.test_registry`, `input.test_input`, `wine.test_wine_upper`, `test_w32exports`, `test_w32r4_stubs` | OK |
| `wine.test_wine_help`, `test_help_render` (8); `test_help_deployment` | OK; 7/8 as rounds 1-2 (`PASS whole Wine WinHelp HLP ...`, `FAIL real CHM viewer window`: its own directive) |
| Wine: `test_upper_dlls`, `test_cached_upper`, `test_fd31_tree`, `test_installer_ui`, `test_filedlg`, `test_folder_options_patch`, `test_crypt_modules`, `test_h1_alertable`, `test_w32a_controls` | 54 OK |
| installers: the tier/protocol/flow group (67), `test_installers`/`test_installer_media`/`test_census_shell`/`test_census_wait` (75), the title group (53, 17 environment skips), `test_census_media` (52, no skip) | OK |

## 9. Round 4: lead decisions of 2026-11-23 03:45

Decisions 3 (a program's own menu, round 3) and 4 (the registry wins over desktop.cfg at logon) are confirmed as they
are. Decision 1 (USER32's own frame follows the display DPI) and decision 2 (a refused SetActiveWindow is quiet) are
implemented here; decision 3 of this round (the integration merge) and its three test-harness repairs are in 9.4;
9.6 lists the runs.

### 9.1 Sources

- Microsoft Learn, SetForegroundWindow, <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow>:
  "An application cannot force a window to the foreground while the user is working with another window. Instead,
  Windows flashes the taskbar button of the window to notify the user." SetActiveWindow
  (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setactivewindow>) "activates a window,
  but not if the application is in the background" and says nothing of a flash.
- ReactOS `win32ss/user/ntuser/winpos.c` (<https://raw.githubusercontent.com/reactos/reactos/master/win32ss/user/ntuser/winpos.c>):
  `co_WinPosSetWindowPos` activates a top-level window without SWP_NOACTIVATE through `co_IntSetForegroundWindow`;
  `co_WinPosShowWindow` reaches activation through `co_WinPosSetWindowPos`. `focus.c`: `co_IntSetForegroundWindow`
  calls `co_IntSetForegroundAndFocusWindow(Window, FALSE, TRUE)` (bFlash TRUE; the flash itself is a FIXME there).
  So ShowWindow and SetWindowPos activation are foreground requests, SetActiveWindow is not one.
- Microsoft Learn, NONCLIENTMETRICS (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-nonclientmetricsa>):
  iBorderWidth "The thickness of the sizing border, in pixels"; iCaptionHeight "The height of caption buttons";
  AdjustWindowRectEx (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-adjustwindowrectex>)
  "Calculates the required size of the window rectangle, based on the desired size of the client rectangle".
- Wine 10.0 `dlls/win32u/defwnd.c adjust_window_rect(rect, style, menu, ex_style, dpi)`
  (<https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/defwnd.c>): the frame and caption from
  `NtUserSystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, ..., dpi)` (`ncm.iBorderWidth`, `ncm.iCaptionHeight + 1`);
  `sysparams.c` scales the metric entries to the DPI (`get_entry_dpi`, `map_to_dpi`: `muldiv(val, dpi, 96)`) and
  answers `SM_CXFRAME = SM_CXDLGFRAME + BorderWidth`, `SM_CYCAPTION = iCaptionHeight + 1`.
- Windows 98 Resource Kit, chapter 24, "Configuring Display Resolution and Colors" (`build/rskt/wrkc24_3.htm`):
  "if you select to change or customize the font size, you must reboot your computer"; the Appearance sizes change at
  once. CiukiOS applies both at once (the desktop redraws its frames), so USER32 follows a change live (9.2).

### 9.2 Decision 1: USER32's frame is the desktop's at every DPI

The desktop draws a captioned window with `theme.h DESK_FRAME_BORDER` and `DESK_FRAME_TITLE`, the active border and
title items of its appearance at the appearance's DPI (`desk_metric`). USER32 had Windows' fixed 3 and 24
(`windows.c u32_frame`), so at 120 DPI CREATE and PLACE named a frame origin 3/24 above the content while the desktop
put the content 4/30 below it: every placement round trip moved a window by (1, 6) pixels, and GetWindowRect,
AdjustWindowRectEx, ClientToScreen and WindowFromPoint disagreed with the screen.

- `apps/desktop/appearance.h ap_caption_frame(record, skin_caption)`: the border item and the title item at the
  record's DPI. The record USER32 has is the Win32 view (`theme.c desk_win32_appearance`), whose title item is Windows'
  iCaptionHeight: while it stands for the skin's own 24-pixel band it is the band less the border and SM_CYBORDER (20).
  Only the desktop knows which (a user may set a 20-pixel title with the skin's border), so it says so:
  `desk_win32_appearance` returns `DESK_WIN32_SKIN_CAPTION`, `cfg_win32_appearance` passes it on (0 once High Contrast
  replaced the sizes) and the desktop sets **`DESK_INPUT_SKIN_CAPTION` = 32** in the flags word of each part of the
  appearance snapshot (`client.c input_state`). The band is then the item plus the border plus one, scaled as one
  figure: the sum of separately scaled parts (SM_CYFRAME + SM_CYCAPTION) misses the desktop's band by one pixel at 121
  of the 193 DPI values from 48 to 240 (not at 96, 120 or 144).
- `sdk/win32/user32/system.c`: the frame in force (`u32_caption_frame`, 3 and 24 without a record) changes only with
  the desktop's record or High Contrast (`caption_frame_refresh` from `appearance_notify` and after every record),
  the two things the desktop redraws its frames for; a program's own SPI write reaches it through the desktop's next
  record. High Contrast's scheme sizes apply whatever the flag (USER32's own overlay, as the desktop applies the
  scheme). `windows.c u32_frame` answers it for every captioned (non-pop-up) top-level window; captionless pop-ups
  keep their exact frame (`u32_popup_border`), child and MDI frames are USER32's own and unchanged.
- A changed frame re-frames the windows: the desktop keeps each frame box and fits the content into it again, so
  each captioned top-level window keeps its rectangle and gets `U32_REFRAME` (private, 0x7ffffff9, a same-process
  notify handled in `u32_invoke` before the window procedure): `u32_reframe` is `SetWindowPos(SWP_FRAMECHANGED |
  SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE)`: WM_NCCALCSIZE, WM_WINDOWPOSCHANGED, WM_SIZE, the
  surface resized, no placement.
- Ordering: `create_window` reads the desktop's record (`u32_settings`) before computing a top-level window's frame
  (a program's first window, before any GetSystemMetrics, at 120 DPI was created with 3/24), and re-frames a window
  whose frame changed during its creation; `AdjustWindowRectEx` reads it too.
- `input.c desk_win32_window_at` (DESK_V3_WINDOW_AT): the Win32 rectangle is now the desktop's frame for every window;
  round 3's `DESK_V3_WIN32_BORDER` and `DESK_V3_WIN32_CAPTION` (3 and 24) are removed.
- GetSystemMetrics keeps Windows' per-item values (fx-syscolor): SM_CYFRAME + SM_CYCAPTION equals the band for the
  skin at 96, 120 and 144 DPI (3 + 21, 4 + 26, 5 + 31); for a classic scheme or a title size the user changed, the
  desktop's band is the title item itself and those two metrics add up to border + 1 more (9.5, decisions).

### 9.3 Decision 2: a refused SetActiveWindow is quiet

**`DESK_V3_ACTIVATE_QUIET` = 2**, a bit of a client's DESK_V3_ACTIVATE app-active word, only with focus 1
(`protocol.c`: never on a deactivation or a desktop event). The desktop's activation refused by the foreground lock
(`client.c fg_admit(..., flash)`) counts and logs the refusal (`why=setactive`) without `desk_notice_attention`.
USER32: `SetActiveWindow` is `u32_set_active(h, 0)` and asks quietly; the activation of SetWindowPos and ShowWindow
(`windows.c`, ReactOS `co_IntSetForegroundWindow`) is `u32_set_active(h, 1)` and SetForegroundWindow sends no bit:
their refusals flash as before. The round-3 behaviour of the refusal (activation within the thread) is unchanged.

### 9.4 Decision 3: the integration merge

The merge of wt/beta-img53L (36ef35334) builds; three host-test harnesses of the merged line failed independently of
this item (the product code of both sides is unchanged by these repairs):

- `tests/host/win32/installers/service_bridge.c` (H1 service bridge, every H1 installer test): fx-bootmap
  (5c1770dce) made `installer_probe.inc`'s `installer_files` a pointer the kernel allocates; the bridge still wrote
  `installer_files.service`. It now points it at a static table.
- `tests/host/desktop/disk_ui_scenario.h exfat_ui_scenario` (`test_deskui.test_files_disk_ui`,
  `test_window_model`): fx-usbstick's exFAT label checks expected the error in the Format dialog's text, fx-nestdlg
  shows it in an error box the dialog owns (`du_dialog_problem`). The three checks now take the owned box and close
  it, as the scenario's own converted check (line 99) does; both sides' behaviour is kept.
- `tests/host/desktop/app_replay.c` (`test_desktop.AppCaseReplayTests`, 7 tests): fx-ntfswrite round 4 (4ff6bb774)
  made Files call `ciuki_compression_step`; the replay's virtual kernel had no stand-in and the replay did not link.
  It answers ENOSYS, as its `ciuki_file_info_set` beside it.

### 9.5 Tests

- `tests/host/desktop/v3_test.c xprocwin_round4` (production desktop, `test_v3`): the quiet bit's parsing (client
  activation only); a refused quiet activation counts as refused, leaves the taskbar button alone, a plain one flashes,
  an allowed one with the bit is activated; for 96, 120 and 144 DPI, the frame `ap_caption_frame` computes from what
  USER gets (the record of `cfg_win32_appearance`, the flag from the INPUT_STATE packets, USER's High Contrast
  overlay) equals the production `DESK_FRAME_BORDER`/`DESK_FRAME_TITLE` after `desk_theme_use` +
  `desk_appearance_use`, for the skin as installed and with a changed colour (3/24, 4/30, 5/36), Windows Standard
  (1/18) and Rose (large) (2/28), a 30- and a 20-pixel title and a 5-pixel border set on the skin, the High Contrast
  Black skin and accessibility High Contrast White (large) (7/31) over the skin; the skin's SM_CYFRAME + SM_CYCAPTION
  equal its band at those DPIs. `xprocwin_round3`'s WINDOW_AT case now runs at the three DPIs: the whole scaled frame
  answers the window, one pixel outside it nothing.
- `tests/host/win32/user32/xprocwin_test.inc test_xprocwin_round4` (`test_user32`, TRACE `fx-xprocwin round 4`): a
  program's first CreateWindowEx reads the desktop's record first (the fake desktop answers the skin at 120 DPI: the
  CREATE carries 292 x 166 under the frame origin); at 96/120/144 DPI the CREATE frame origin and content size,
  GetWindowRect, GetClientRect, ClientToScreen, AdjustWindowRectEx, GetWindowInfo.cxWindowBorders, the rectangle
  after a CONFIGURE and the PLACE of a move; a WS_POPUP | WS_BORDER window keeps its 1-pixel frame; a record without
  the flag (Windows Standard at 120 DPI: 1/23) and High Contrast (9/39 at 120 DPI, then off); a new record re-frames a
  window (rectangle kept, client 290 x 159, WM_NCCALCSIZE < WM_WINDOWPOSCHANGED < WM_SIZE, RESIZE 290 x 159, no
  PLACE) and the same record again changes nothing; SetActiveWindow sends app-active 1 | DESK_V3_ACTIVATE_QUIET,
  ShowWindow, SetWindowPos and SetForegroundWindow send 1. Checked to fail without the `u32_settings` read in
  `create_window` (the CREATE then carried the 3/24 content size).
- `tests/host/abi_layout_test.c`: `DESK_INPUT_SKIN_CAPTION` 32 (disjoint from the other INPUT_STATE flags),
  `DESK_V3_ACTIVATE_QUIET` 2; round 3's `DESK_V3_WIN32_BORDER/_CAPTION` row removed. `docs/developer-api.md`
  regenerated.
- The scheme fixtures send what the desktop sends: `tests/host/desktop/syscolor_dump.c` prints `tag=hex:N` with the
  record's flag, `tests/host/win32/dialogs/schemes.inc` loads it with `u32_appearance_load_caption`, the H1 adapter
  has the option `appearancecaption=1` (`h1_game.c`, the flag on every INPUT_STATE part) and
  `tests/host/win32/wine/test_syscolor_frames.py` passes it. With the flag every Ciuki Blue and Platinum frame of the
  dialogs suite (6) and of the Wine suite (4) is byte-identical to its golden. The High Contrast frames changed, as
  decision 1 requires (their windows now have the scheme's 1-pixel border and 20-pixel band, as the desktop draws
  High Contrast): the six of `tests/host/win32/dialogs/syscolor-goldens.json` (Notepad, controls, property sheet of
  High Contrast Black and White) and the two Open boxes of `tests/host/win32/wine/syscolor-frames-goldens.json`
  (421 x 240 instead of the skins' 423 x 242: COMDLG32 sizes the box partly from GetSystemMetrics, which for a
  scheme other than the skin add up to the band plus border plus one). Reviewed by eye
  (`build/codex/fx-syscolor-frames/scheme-hc-*.png`, `wine-hc-*-open.png`) and re-pinned with
  `CIUKI_SYSCOLOR_PIN_FRAMES=1` and `CIUKI_SYSCOLOR_PIN_WINE_FRAMES=1`; both suites then pass unpinned.

### 9.6 Results (host, this worktree, one suite at a time, `nice -n 19`, final code)

Core PEs rebuilt in the worktree (`scripts/win32/builtins.py`), the Help candidate rebuilt
(`wine_help.py cached-build`); `config/wine-upper.json` unchanged (the canonical build refreshes its core hashes).

| Suite | Result |
| --- | --- |
| i686 `ciuki-cc -O2 -Wall -Wextra -Werror` of the 10 touched desktop and USER32 files | OK |
| `scripts/test/host_kernel_tests.sh --abi` | PASS, 4877 contract checks |
| desktop: `test_v3` (round 2, 3 and 4 lines, goldens unchanged), `test_window_model` (3), `test_desktop` (44, 3 environment skips), `test_deskui.test_files_disk_ui`, `test_win32_adapter` (7), `test_settings_save2` (4), `test_syscolor` (2) | OK |
| `user32.test_user32`, `test_resource_strings`, `test_gl_lease_patterns` | OK, `TRACE fx-xprocwin round 4` |
| `installers.test_xprocwin` (two H1 processes) | OK, `PASS xprocwin 49 checks` |
| `installers.test_host_services` (31), `dialogs.test_dialogs` (41, HC scheme frames re-pinned after review), `proc.test_w32srv`, `security.test_win32_broker`, `win32.test_registry` (26), `input.test_input` (5), `test_w32exports` + `test_w32r4_stubs` (15, 1 skip: no canonical image) | OK |
| `wine.test_wine_upper` | 26 OK, 1 skip: core PEs changed since the record (USER32 rebuilt) |
| `wine.test_wine_help`, `test_help_render` (8); `test_help_deployment` | OK; 7/8 as rounds 1-3 (`PASS whole Wine WinHelp HLP ...`, `FAIL real CHM viewer window`: its own directive) |
| Wine: `test_upper_dlls`, `test_cached_upper`, `test_fd31_tree`, `test_installer_ui`, `test_filedlg`, `test_folder_options_patch`, `test_crypt_modules`, `test_h1_alertable`, `test_w32a_controls` (54); `test_syscolor_frames` (HC Open boxes re-pinned after review) | OK |
| installers: the tier/protocol/flow group (67), `test_installers`/`test_installer_media`/`test_census_shell`/`test_census_wait` (75), the title group (53, 17 environment skips), `test_census_media` | OK; census 52, no skip |

## 10. Round 5: lead decisions of 2026-11-23 06:35

Decision 1 (USER32 wrote its Win32 view of the scheme to desktop.cfg as the desktop's record: reproduce, fix) and
decision 2 (a live DPI change keeps each window's client area) are implemented here. Decision 3 (non-skin schemes drawn
as border + caption + 1) is its own directive after the package: not done here (10.5). 10.6 lists the runs (decision 4).

### 10.1 Sources

- Microsoft Learn, SystemParametersInfoA, <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa>:
  fWinIni SPIF_UPDATEINIFILE "Writes the new system-wide parameter setting to the user profile", SPIF_SENDCHANGE
  "Broadcasts the WM_SETTINGCHANGE message after updating the user profile"; SPI_SETNONCLIENTMETRICS "Sets the metrics
  associated with the nonclient area of nonminimized windows"; SPI_SETFONTSMOOTHING "Enables or disables the font
  smoothing feature".
- Wine 10.0 `dlls/win32u/sysparams.c` (<https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/sysparams.c>):
  `save_entry` writes the value to the user's key and deletes the volatile copy with SPIF_UPDATEINIFILE, and only to the
  volatile key without it; `load_entry` reads the volatile value first. So a write without the flag is in force for the
  session (every process reads it) and never reaches the profile. Entries `BOOL_ENTRY(DRAGFULLWINDOWS, FALSE,
  DESKTOP_KEY, "DragFullWindows")`, `UINT_ENTRY(FONTSMOOTHING, 2, DESKTOP_KEY, "FontSmoothing")`, the WindowMetrics
  `TWIPS_ENTRY`s (BorderWidth, CaptionHeight, CaptionWidth, MenuHeight, MenuWidth, ...).
- ReactOS `win32ss/user/ntuser/sysparams.c` (<https://raw.githubusercontent.com/reactos/reactos/master/win32ss/user/ntuser/sysparams.c>):
  `SpiSetInt` sets the value in memory and stores it with `SpiStoreSzInt` only when `fl & SPIF_UPDATEINIFILE`;
  `case SPI_SETDRAGFULLWINDOWS: return SpiSetInt(&gspv.bDragFullWindows, uiParam, KEY_DESKTOP, VAL_DRAG, fl)`; the font
  smoothing value is read as `SpiLoadInt(KEY_DESKTOP, VAL_FONTSMOOTHING, 0) == 2`; `SPI_SETMENUANIMATION` is
  `SpiSetUserPref(UPM_MENUANIMATION, ...)` and `sysparams.h` defines `UPM_MENUANIMATION = 0x02` (a bit of the binary
  UserPreferencesMask). `SPI_SETNONCLIENTMETRICS` sets `gspv.ncm`, stores the WindowMetrics values with the flag, then
  calls `SpiNotifyNCMetricsChanged`, which re-frames every top-level window with
  `co_WinPosSetWindowPos(..., rcWindow.left, rcWindow.top, width, height, SWP_FRAMECHANGED | SWP_NOACTIVATE |
  SWP_NOCOPYBITS | SWP_NOMOVE | SWP_NOZORDER | SWP_NOREDRAW)`: a metrics change keeps each window's rectangle.
  `MinAnimate` (the window animation's registry value) occurs in neither ReactOS file, and the Microsoft registry pages
  for it could not be reached; it is not written (10.2).
- Windows 98 Resource Kit, chapter 24, "Configuring Display Resolution and Colors" (`build/rskt/wrkc24_3.htm`):
  Display Properties "Change color schemes and text styles in all screen elements, including fonts used in dialog
  boxes, menus, and title bars"; for the font size "You must shut down and restart Windows 98 for the font size changes
  to take effect". A program therefore never sees its client area change under it with the text size on Windows 98:
  every window is created again, around the client area its program asks for.
- CiukiOS Display Properties (`apps/control/app.c`, Effects and Appearance pages): the four Effects boxes (large icons,
  window contents while dragging, font smoothing, "Animate windows, menus and lists", which sets the menu and window
  animation together, KB187222), the Appearance items' sizes and fonts, the text size; the four NONCLIENTMETRICS widths
  (iScrollHeight, iCaptionWidth, iSmCaptionWidth, iMenuWidth) are not on them, and the desktop draws none of them.

### 10.2 Decision 1: a program's SPI writes never replace the desktop's record

**The defect.** USER32 answers SystemParametersInfo from the Win32 view of the desktop's record (`theme.c
desk_win32_appearance`): for the skin, iCaptionHeight 20 for the 24-pixel band (SM_CYCAPTION 21), iMenuHeight 18 for
the 19-pixel rows, SM_CXICON 32 and a 9-point icon font for the 48-pixel Inter 13 icons, the faces as two names. For
SPI_SETDRAGFULLWINDOWS, SPI_SETFONTSMOOTHING, SPI_SETMENUANIMATION, SPI_SETANIMATION and SPI_SETNONCLIENTMETRICS it
wrote that whole view to desktop.cfg as `appearance=` (`runtime.c u32_appearance_commit`, whatever the SPIF flags), and
the desktop's theme poll took it as its own record. A program that only re-applied what it had read left the desktop
drawing a 20-pixel band, 18-pixel menus and 32-pixel icons. Reproduced in `v3_test.c xprocwin_round5` on the
production desktop (that record read back: `DESK_FRAME_TITLE` 20, menu rows 18) and asserted gone in
`user32_test.c test_g23_appearance` (no file is written; the old test asserted the write).

**The fix.**

- USER32 (`sdk/win32/user32/system.c`) sends each such write to the desktop: **`DESK_APPEARANCE_SPI` = 134** (client to
  desktop, connection scope, a request token, `DESK_APPEARANCE_SPI_BYTES` = 56; 133 is fx-mail's DESK_URL_OPEN), with
  the layout of the new shared header `apps/desktop/appearance_spi.h` (`struct ap_spi`, `ap_spi_encode/decode`). Only
  what the program changed against what USER had reported travels, in 96-DPI units of the Win32 view: an effect bit
  (37, 73 inverted, 75, 0x1003); for NONCLIENTMETRICS each size that differs from what SPI_GETNONCLIENTMETRICS
  answered (iBorderWidth, iScrollWidth, iCaptionHeight, iSmCaptionHeight, iMenuHeight, and the four widths) and each
  font whose height, weight or italic differs, with its face only when it names one of the desktop's two families
  (Inter, Inconsolata, `ap_font_face`; "Tahoma" or "MS Sans Serif" leave the desktop's face). Sizes and points are
  checked as before (ERROR_INVALID_PARAMETER, nothing sent). USER writes no file (`u32_appearance_commit` and its
  profile path helper are removed); a refused request keeps the value.
- The desktop (`client.c appearance_spi`) maps the write back to its own record (`settings.c cfg_win32_spi`,
  `appearance_spi.h ap_spi_apply`, the inverse of `desk_win32_appearance`): an iCaptionHeight equal to the skin's band
  less its border and SM_CYBORDER is the skin's band while the border is the skin's, iMenuHeight 18 is the skin's 19,
  a border change keeps the caption the program saw, a family maps to the skin's own face for the item when it is of
  that family; then `cfg_appearance_normalise` (an untouched skin stays "no appearance"). The Win32 view of the result
  is what the program set. It draws the record (`desk_theme_use`, `desk_appearance_use`, `desk_theme_changed`) and
  sends it to every program (`desk_preferences_changed`): the caller gets it before its RESULT, so the call returns
  with the value in force. RESULT -EINVAL (not a valid record: a caption below Appearance's 18 pixels), -EPERM (no
  shell, session gate, power transition).
- SPIF_UPDATEINIFILE: the desktop saves its own record in its own units (desktop.cfg through its writer; HKCU through
  the registry copy, `scheme_registry_dirty`). Without it the change is the session's, as Wine's volatile key:
  `struct desk_spi_durable` keeps the record desktop.cfg holds; `desk_preferences_persistent` (every save) and the
  registry copy use it, the theme poll compares the file with it (`desk_spi_durable_view`), a later write with the
  flag applies to both, and a file reload, a logon or a different file ends it (`desk_spi_durable_end`). The SetSysColors
  overlay stays across such a write (it is no colour: `syscolor_base` is taken again).
- SPIF_SENDCHANGE: the caller's USER32 tells its own top-level windows (WM_SETTINGCHANGE with the action), the desktop
  tells the native windows and every other Win32 program (`DESK_SETTING_CHANGED`, SPI, action).
- What the desktop applies: every value its Display Properties expose (the Effects, the Appearance sizes and fonts),
  as Windows applies them; the four widths it does not draw stay in the record for USER and the registry copy; a face
  outside its two families keeps its face. The registry copy (`scheme_registry.h`) now also writes `DragFullWindows`
  ("1"/"0") and `FontSmoothing` ("2"/"0") under `HKCU\Control Panel\Desktop`; menu animation (a bit of the binary
  UserPreferencesMask) and the window animation (no primary source reached for `MinAnimate`) are not written.

### 10.3 Decision 2: a live text-size change keeps every client area

- Desktop (`client.c desk_frames_follow`, called from `desk_theme_changed` after every appearance change): when the
  frame metrics change together with the appearance's dpi, every window (not the desktop's own, not a captionless
  pop-up) keeps its content: the frame grows or shrinks by 2 x border on the width and title + border on the height,
  its top left corner fixed; a minimized or hidden window's frame (its restore place) too; a maximized window keeps
  filling the work area, its restore frame keeps its content and a native one is configured with its new content; a
  rolled-up window keeps its title band and its unrolled height follows. Any other frame change (an Appearance size, a
  scheme, High Contrast) keeps the frames as before (ReactOS `SpiNotifyNCMetricsChanged`), and a rolled-up window takes
  the new band height. The desktop logs `[desktop] frames follow border=.. title=.. dpi=.. keep=content|frame`.
- USER32 (`system.c caption_frame_refresh`, `windows.c u32_reframe`): the frame records the record's dpi
  (`u32_caption_dpi`); when it changes, `U32_REFRAME` carries the old frame (border | band << 16) and keep-client: the
  window's new rectangle is its old client size inside the new frame, same top left corner, placed as the desktop
  already placed it (`u32_set_window_pos(..., U32_POS_DESKTOP)`: WM_NCCALCSIZE, WM_WINDOWPOSCHANGED, no WM_SIZE, no
  surface change, no PLACE unless the program changes the size in WM_WINDOWPOSCHANGING); a minimized or maximized
  window's restore rectangle keeps its client area, a maximized window keeps its rectangle (frame-only re-frame). A
  window created while the dpi changed is re-framed the same way.

### 10.4 Tests

- `tests/host/desktop/v3_test.c xprocwin_round5` (production desktop, `test_v3`, `PASS fx-xprocwin round 5`): the
  packet (direction, token, no window, every field and padding byte); the defect reproduced; on the skin at 96 DPI with
  two programs: a write of the unchanged metrics with SPIF_UPDATEINIFILE | SPIF_SENDCHANGE leaves "no appearance",
  draws nothing differently, saves no `appearance=`, and the other program hears the action (the caller does not);
  the four Effects off and on (the record keeps 24/19/48, desktop.cfg gets the desktop's units, the Win32 view the
  effect); caption 30 then 20 (the skin's 24 again), menu 22 then 18 (19 again), border 5 (caption 20 kept) then 3, a
  caption font, the message font's family and back, a width; a session-only caption (drawn, not saved, the durable
  record unchanged), a saved menu during it, then the caption saved (the session has nothing of its own);
  -EINVAL and -EPERM change nothing; the caller's new record precedes its RESULT. Decision 2: 96 -> 144 -> 96 DPI
  keeps a window's content (frame 210 x 141 at 144 DPI around 200 x 100), its origin, a pop-up's frame, a maximized
  window's frame and its restore frame's content, a rolled-up window's band; a 30-pixel title at 96 DPI keeps the frame.
- `tests/host/win32/user32/xprocwin_test.inc test_xprocwin_round5` (`test_user32`, `TRACE fx-xprocwin round 5`):
  unchanged NONCLIENTMETRICS send only the action and flags; caption 30 px at 120 DPI (24), a 12-point caption font, a
  family, an unknown face not sent; the desktop's new record is answered when the call returns; a caption below 18 is
  refused before anything travels; SPIF_SENDCHANGE reaches the program's own window; 96 -> 144 DPI grows a minimized and
  a maximized window's restore rectangle by (4, 14) and keeps the maximized rectangle. `test_xprocwin_round4`'s live
  case: 96 -> 144 DPI keeps the client area 294 x 173 (rectangle 304 x 214, no WM_SIZE, RESIZE or PLACE); Windows
  Standard at 144 DPI keeps the rectangle (client 300 x 185, WM_SIZE, RESIZE, no PLACE). The user32 fixture answers
  `DESK_APPEARANCE_SPI` as the desktop does (the write applied to its record and sent back before the RESULT).
- `test_g23_appearance`: refused writes keep the values; the four Effects and an unchanged NONCLIENTMETRICS go to the
  desktop with the expected bytes, are answered from its record, and no desktop.cfg is written (machine or profile).
- `tests/host/desktop/syscolor_test.c`: the registry copy holds DragFullWindows and FontSmoothing for every scheme, and
  for the skin with both Effects off (61 schemes).
- `tests/host/abi_layout_test.c`: DESK_APPEARANCE_SPI 134, 56 bytes, the field indices and `struct ap_spi` one field
  per line; `docs/developer-api.md` regenerated.

### 10.5 Not done here

- Decision 3 (non-skin schemes and user title sizes drawn as border + caption + 1, so that GetSystemMetrics adds up
  to the desktop's band for every scheme): its own directive after the package, as the lead decided. Until then a
  program that sets iCaptionHeight to exactly the skin's band (24) or iMenuHeight to the skin's 19 reads back 20 or 18
  (the forward conversion of `desk_win32_appearance` is not one to one there).
- The window animation and menu animation in the registry copy (MinAnimate: no primary source reached; menu animation:
  a bit of the binary UserPreferencesMask whose other bits CiukiOS does not keep).
- SPI_SETICONMETRICS, SPI_SETICONTITLELOGFONT and the icon spacing stay this process's own (unchanged by this round).
- A session-only write reaches the desktop's frames and Win32 programs; native programs draw their own content from
  desktop.cfg (as with the SetSysColors overlay).
- A frame change other than the text size still leaves a native window's content well changed without telling the
  program (pre-existing; a resizable native client whose resize handshake is in flight fails the desktop's surface-swap
  size check and is closed): reported to the lead as a decision.

### 10.6 Results (host, this worktree, one suite at a time, `nice -n 19`, final code)

Core PEs rebuilt in the worktree (`scripts/win32/builtins.py`); `config/wine-upper.json` unchanged (the canonical build
refreshes its core hashes).

| Suite | Result |
| --- | --- |
| i686 `ciuki-cc -O2 -Wall -Wextra -Werror` of the 9 touched desktop and USER32 files | OK |
| `scripts/test/host_kernel_tests.sh --abi` | PASS, 4877 contract checks |
| desktop: `test_v3` (`PASS fx-xprocwin round 5`, rounds 2-4 lines, frame goldens unchanged), `test_window_model` (3; 12829 + 35 frames identical to a full redraw, 704 s), `test_desktop` (44, 3 environment skips), `test_syscolor` (2, 61 schemes), `test_settings_save2` (4), `test_win32_adapter` (7) | OK |
| `user32.test_user32.User32Tests.test_production_user32` | OK, `TRACE fx-xprocwin round 5` and the updated round 4 and G23 lines |
| `dialogs.test_dialogs` | 41 OK, goldens unchanged |
| `installers.test_xprocwin` (two H1 processes) | OK, `PASS xprocwin 49 checks` |
| Wine: `test_syscolor_frames` (goldens unchanged), `test_wine_upper` | OK; 26 with 1 skip (core PEs changed since the record) |

## 11. Round 6: lead decisions of 2026-11-23 08:15

Decision 1 (native windows on every frame change), decision 2 (recorded here), decision 3 (MinAnimate and the
menu-animation bit of UserPreferencesMask) and decision 4 (title and menu in Windows' units for every scheme, drawn
as border + caption + 1) are implemented here; 11.6 lists the runs (decision 5).

### 11.1 Sources

- Microsoft Learn, Windows 2000 Registry Reference, MinAnimate
  (<https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc938230(v=technet.10)>):
  `HKCU\Control Panel\Desktop\WindowMetrics`, REG_SZ, 0 "Window does not animate while being resized", 1 "Window
  animates while being resized", set from Display's Effects tab; "Windows 2000 does not add this entry to the registry".
- Microsoft Learn, Windows 2000 Registry Reference, UserPreferencesMask
  (<https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc957204(v=technet.10)>):
  `HKCU\Control Panel\Desktop`, REG_BINARY, default 0x80003E9E; bit 1 "Menu animation" (default 1, effect from bit 9),
  bits 2, 3, 4, 7, 9-13 and 31 set by default (combo box animation, list box smooth scrolling, gradient captions, hot
  tracking, menu fade, selection fade, tool tip animation and fade, cursor shadow, UI effects). The page names no
  Windows version; no Windows 98 table was reachable (the Resource Kit text in `build/rskt` has neither value).
  KB187222 (Windows 98, "Cannot Clear the Animate Windows, Menus And Lists Check Box",
  <https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/187/222.HTM>) shows Windows 98 keeping the same
  REG_BINARY UserPreferencesMask under `HKCU\Control Panel\desktop` for that check box.
- Wine 10.0 `dlls/win32u/sysparams.c`: `USERPREF_ENTRY(MENUANIMATION, 0, 0x02)` (byte 0, mask 0x02 of
  UserPreferencesMask); `get_system_metrics`: SM_CYCAPTION = iCaptionHeight + 1, SM_CYMENU = iMenuHeight + 1.
  ReactOS `win32ss/user/ntuser/sysparams.c`: `SpiGetUserPref(UPM_MENUANIMATION, ...)`, the mask written as four bytes
  (`RegWriteUserSetting(KEY_DESKTOP, VAL_USERPREFMASK, REG_BINARY, &dwRegMask, sizeof(DWORD))`); "MinAnimate" occurs in
  neither Wine nor ReactOS (Wine answers iMinAnimate 0 and ignores SPI_SETANIMATION).
- The desktop's resize handshake (`apps/desktop/client.c desk_receive`): a surface swap whose serial equals
  `resize_serial` must have exactly the frame's content size, one below it is an intermediate swap checked against the
  window's limits only; libdeskui (`apps/libdeskui/client.c`) refuses an uncommitted CONFIGURE for a non-resizable
  window and a serial that does not grow; the DOS box (`apps/dosbox/dosbox.c`) closes on a CONFIGURE of any size but
  its screen's.

### 11.2 Decision 1: native windows on every frame change

`client.c desk_frames_follow` (from `desk_theme_changed`, after every Appearance size, scheme, High Contrast or text
size change):
- A resizable native window (libdeskui, v2.1 with DESK_RESIZABLE) follows the Win32 rule: its frame stays (at a new
  dpi its content stays and the frame grows, round 5), a maximised one keeps the work area (its restore frame keeps its
  content at a new dpi); the content well is fitted to the window's own minimum, maximum and steps (`native_fit`), and
  the window gets a CONFIGURE for it under a fresh `resize_serial`. A swap already on its way for the previous serial
  is then an intermediate swap (accepted within the limits), so a handshake in flight is never compared with the new
  metrics; before, the swap's serial was still `resize_serial`, its size failed the exact check against the new
  content and the desktop sent DESK_CLOSED and dropped the program.
- A non-resizable native window (a fixed libdeskui window, the DOS box) keeps its content and its frame grows or
  shrinks around it (top left corner fixed), rolled-up and maximised DOS boxes included (a maximised DOS box is moved to
  the work area's corner with its own size; its restore frame grows the same way). No CONFIGURE: neither libdeskui nor
  the DOS box accepts a new size. Round 5's dpi path configured a maximised native window with its frame's new content,
  which a maximised DOS box would have answered by closing; that is gone.
- Win32 windows are unchanged (USER32 re-frames them, rounds 4 and 5). The log line gains the counts:
  `[desktop] frames follow border=.. title=.. dpi=.. keep=content|frame native_configured=N native_kept=N`.

### 11.3 Decision 2: session-only writes and native programs

Accepted as option (a) for now: a SystemParametersInfo write without SPIF_UPDATEINIFILE is the session's; the desktop
draws it in its own frames and sends it to every Win32 program, while native programs (libdeskui) keep drawing their
content from desktop.cfg (`desk_theme_poll`), which holds the durable record, as with the SetSysColors overlay.

### 11.4 Decision 3: MinAnimate and UserPreferencesMask

`scheme_registry.h desk_scheme_registry_write` also writes `WindowMetrics\MinAnimate` REG_SZ "1" (window animation on)
or "0" (`AP_NO_WINDOW_ANIMATION`), and `Control Panel\Desktop\UserPreferencesMask` REG_BINARY, four little-endian
bytes: the reference's default 0x80003E9E with bit 1 from `AP_MENU_ANIMATION` (0x80003E9E on, 0x80003E9C off;
`desk_scheme_preferences_mask`). The other bits are the reference's defaults, not CiukiOS preferences.

### 11.5 Decision 4: one unit for the title and the menu

- Every appearance record holds the title item as Windows' iCaptionHeight and the menu item as iMenuHeight: the skins'
  own record (`theme.h desk_skin_appearance`, `appearance.h ap_default`) is now title 20 and menu 18 (it was 24 and 19,
  which USER converted to 20 and 18); classic and High Contrast schemes already held Windows' values.
- The desktop draws a captioned frame's band as border + caption + 1, scaled as one figure (`theme.c
  desk_frame_title`, `appearance.h ap_caption_frame`, the same function USER frames with): 3 + 20 + 1 = 24 for the
  skins (unchanged), 1 + 18 + 1 = 20 for Windows Standard (was 18), 1 + 20 + 1 = 22 for High Contrast Black. Menu rows
  are iMenuHeight + 1 = SM_CYMENU (`desk_metric(AP_MENU, ...)`), native menu bars one pixel more (`desk_menu_bar`,
  libdeskui `DU_MENUBAR`), as the skins' 19-pixel rows under a 20-pixel bar; the shell's menu rows follow the rows.
- `desk_win32_appearance` converts neither item any more and returns DESK_WIN32_SKIN_CAPTION for every scheme; the
  desktop therefore sets DESK_INPUT_SKIN_CAPTION on every snapshot and USER32 no longer reads it (`ap_caption_frame`
  lost its flag argument). `ap_spi_apply` stores a program's iCaptionHeight and iMenuHeight as set. A program that sets
  24 or 19 on the skin reads back 24 (band 28) and 19 (rows 20); 20 and 18 are the skin's own again.
- Saved records: `ap_encode` marks the current units in the effects word of the text (`AP_RECORD_UNITS` 0x8000, above
  every effect bit; desktop.cfg `appearance=`, `appearance_saved<n>=`, `desktop_theme<n>.appearance=` and the
  DESK_INPUT_STATE parts). `ap_decode` converts an unmarked record once as USER saw it (`ap_record_migrate`: a title of
  24 over a 3-pixel border becomes 20, a menu of 19 becomes 18), so a profile saved before this round keeps its Win32
  view and the skins' look; a classic scheme or a size the user set keeps its numbers and is now drawn border +
  caption + 1 (its band grows by border + 1, as decided).
- Frames reviewed by eye: `test_themes` renders every supplied scheme and theme; the skins' frames (Ciuki Blue,
  Platinum, Ciuki Blue at 120 DPI, Ciuki Blue after Windows Standard) and every icons frame are unchanged; the desktop
  and dialogs frames of the 31 classic and High Contrast schemes changed. Side-by-side before/after crops of Windows
  Standard, High Contrast Black, High Contrast White (extra large), Rose (large) and others were checked (captions two
  pixels taller with text, icon and buttons centred; menu bars and rows one or two pixels taller; Start menu rows one
  pixel taller; nothing clipped); the comparison images are in `build/codex/fx-xprocwin-r6-frames/compare/`, and
  `tests/host/desktop/themes-goldens.json` was re-recorded (68 digests).

### 11.6 Tests

- `tests/host/desktop/v3_test.c xprocwin_round6` (`PASS fx-xprocwin round 6`): on the production desktop, a resizable
  libdeskui window with CONFIGURE serial 1 (400 x 288) in flight when a 30-pixel caption arrives keeps its frame, gets
  CONFIGURE serial 2 for 400 x 278, its serial-1 swap of 400 x 288 is accepted and serial 2 applied; an 8-pixel-step
  window is fitted on its grid; a fixed window and a maximised DOS box keep 320 x 240 and 640 x 400 and get no
  CONFIGURE; 96 -> 144 DPI keeps every native content and configures the resizable one with it; a maximised resizable
  window keeps the work area and is configured with its new content. Decision 4: the skin's record 20/18/3; caption 24
  (band 28, read back 24) and menu 19 (rows 20, bar 21, read back 19) through DESK_APPEARANCE_SPI, saved and decoded
  the same; every iCaptionHeight and iMenuHeight 18..40 reads back with band = border + caption + 1 and rows =
  iMenuHeight + 1; Windows Standard 1/20/19/20; unmarked records migrated (skin 24/3 and 19, not a 24 over a 1-pixel
  border, a classic scheme unchanged), also through `cfg_parse` of `appearance=` and `appearance_saved0=`.
  `xprocwin_round4`/`round5` and `appearance_snapshots` updated to the new units.
- `tests/host/win32/user32/xprocwin_test.inc test_xprocwin_round6` (`TRACE fx-xprocwin round 6`): on the skin a
  program's SPI_SETNONCLIENTMETRICS with iCaptionHeight 24 and iMenuHeight 19 reads back 24/19, SM_CYCAPTION 25,
  SM_CYMENU 20, SM_CYFRAME + SM_CYCAPTION = 28 = USER's band; 20/18 give 24 again. Round 4's classic and High Contrast
  frames (Windows Standard 1/25 and High Contrast White (large) 9/49 at 120 DPI, Windows Standard 2/30 at 144 DPI) and
  G23's SM_CYCAPTION (31 at 144 DPI) updated.
- `tests/host/desktop/syscolor_test.c`: UserPreferencesMask (REG_BINARY, 4 bytes, 0x80003E9E/0x80003E9C) and
  MinAnimate ("1"/"0") for every scheme, plus the skin with menu and window animation off (62 schemes); a classic
  scheme's iMenuHeight is its own exactly.
- `tests/host/abi_layout_test.c`: `AP_RECORD_UNITS` 0x8000 outside the effect bits. No opcode, syscall or kernel ABI
  change.

### 11.7 Results (host, this worktree, one suite at a time, `nice -n 19`, final code)

Core PEs rebuilt (`scripts/win32/builtins.py`) and the Help candidate rebuilt (`scripts/win32/wine_help.py
cached-build`, its overlay set now includes `appearance_spi.h`, which `protocol.c` includes since round 5);
`config/wine-upper.json` unchanged.

| Suite | Result |
| --- | --- |
| i686 `ciuki-cc -O2 -Wall -Wextra -Werror` of the 10 touched or dependent desktop, libdeskui, Control Panel and USER32 files | OK |
| `scripts/test/host_kernel_tests.sh --abi` | PASS, 4877 contract checks |
| desktop: `test_v3` (`PASS fx-xprocwin round 6`, rounds 2-5, frame goldens unchanged), `test_themes` (74 round trips; 68 classic/High Contrast digests re-pinned after review), `test_syscolor` (62 schemes), `test_window_model` (3; 12829 + 35 frames, 707 s), `test_desktop` (44, 3 environment skips; 2 High Contrast Start-menu digests re-pinned after review), `test_settings_save2` (4), `test_win32_adapter` (7) | OK |
| `user32.test_user32.User32Tests.test_production_user32` | OK, `TRACE fx-xprocwin round 6` |
| `dialogs.test_dialogs` | 41 OK; 6 High Contrast scheme frames re-pinned after review |
| `installers.test_xprocwin` (two H1 processes) | OK, `PASS xprocwin 49 checks` |
| installers: `test_installers` (10), `test_census_media` (52, 3147 s), `test_census_shell` (4), `test_census_wait` (31) | OK |
| Wine: `test_syscolor_frames` (goldens unchanged; its record probe is now rebuilt with appearance.h), `test_wine_upper` (26, 1 skip: core PEs changed since the record), `test_wine_help`, `test_help_render`, `test_installer_ui` | OK |
| Wine: `test_help_deployment` | 7/8 as in rounds 1-5: the WinHelp (USER32) half of the whole-viewer case passes; `FAIL real CHM viewer window` is the CHM half (its own directive) |

## 12. Round 7 (integration): lead decisions of 2026-11-23 23:05

Round 6 committed (f8d694707). Decisions 1 and 2 are recorded here; the merge of `wt/beta-img53L` (fx-wormsplay,
fx-uismall, fx-mmfm, fx-xf6, fx-nestdlg, fx-mail, desktop fixes) is resolved and the per-frame lookup cost checked.

### 12.1 Decision 1: UserPreferencesMask 0x80003E9E with bit 1 live

Accepted (option a). Source gap: the only table of the mask's bits reached is the Windows 2000 Registry Reference
(11.1, default 0x80003E9E), which names no Windows version and sets bits Windows 98 does not define (selection fade,
tool tip fade, cursor shadow). No Windows 98 table was found: the Windows 98 Resource Kit text (`build/rskt`) mentions
neither UserPreferencesMask nor MinAnimate, and KB187222 shows only that Windows 98 keeps the same REG_BINARY value
under `HKCU\Control Panel\desktop`. The bits other than bit 1 are therefore the Windows 2000 reference's defaults, not
Windows 98's or CiukiOS preferences; they are to be revisited if a Windows 98 source turns up.

### 12.2 Decision 2: uniform menu rule

Accepted (option a): rows = iMenuHeight + 1 (= SM_CYMENU) and a native menu bar one pixel more for every scheme, which
keeps fx-syscolor's metrics (SM_CYMENU = iMenuHeight + 1 and the 1-pixel line under the bar).

### 12.3 Merge of wt/beta-img53L

Conflicts resolved keeping both sides: `apps/desktop/client.c` (both includes: `appearance_spi.h` and fx-mail's
`attachment_open.h`); `apps/desktop/desktop.c` (round 2's `process_chain` and fx-animsmooth's `frame_boost`, both
assigned at start-up); `tests/host/abi_layout_test.c` (fx-uismall's `show_comp_color` row and round 3's foreground
registry rows); `tests/host/desktop/disk_ui_scenario.h` (identical assertions, the integration line's comments);
`tests/host/desktop/v3_test.c` (rounds 2-6 plus fx-bksp's `bksp_text_routing` and fx-q3keys' `q3keys_stale_alt`);
`tests/host/win32/installers/service_bridge.c` (one static table for the probe, as round 4 resolved it).

### 12.4 Per-frame lookups of other processes' windows

fx-wormsplay (docs/validation/fx-wormsplay.md) measured ~350 w32srv round trips a second from Worms Armageddon's front
end asking IsWindow/IsWindowVisible about the controls of a closed screen every frame, each with a 64 KiB reply buffer
(VirtualAlloc/Free), and added a ring of the handles the process itself destroyed. On the merged tree:

- **Reply buffer.** Every `u32_directory` request allocated `W32R_MAX` (70 KiB) for its reply in USER and ntdll's
  transport allocated the same again for the pending transaction (`server.c start`: header + request + capacity). The
  capacity is now the most w32srv can answer to the operation (`w32/server.h w32r_directory_reply_max`: a window record
  and its title, 80 + 1021 = 1101 bytes, for W32R_WINDOW_GET/ENUM; a class name for W32R_WINDOW_CLASS; nothing for
  ALLOC/SET/FREE; W32R_DATA + W32R_NAME for every other operation), in one heap block with the request. The bound is
  the server's own: titles are under W32R_NAME bytes (`registry.c wr_name`), and `wr_dispatch` checks the same bound
  (it required W32R_DATA + W32R_NAME for every directory call); the transport drops the channel on a reply larger than
  its capacity, so an operation whose reply is not bounded keeps W32R_MAX.
- **What may be cached.** Windows 98 answers these calls from USER's shared heap (Windows 98 Resource Kit, chapter 28,
  quoted in `foreign.c`) and Wine 10.0 from its shared handle table (`dlls/win32u/handle.c`), so a live window's state
  is never stale there: a live foreign window is still asked of w32srv each time (its owner may hide, move or destroy
  it at any moment; CiukiOS has no shared window memory). What can be kept is the answer for a destroyed window:
  w32srv issues window handles from a counter that only grows (`directory.c wr_new_id`, the reserved block
  checkpointed), so a handle it once issued and no longer knows never names a window again. `u32_directory_window`
  now adds such a handle (ERROR_INVALID_WINDOW_HANDLE from W32R_WINDOW_GET, at or below the highest handle w32srv has
  named to this process) to fx-wormsplay's ring, so windows another process destroyed answer at once from the first
  answer on, as the process's own destroyed windows do. A handle above every one issued so far is always asked (it may
  be the next window's).
- **Count.** `runtime.c u32_directory_rpcs` counts the requests USER makes; `xprocwin_test.inc test_xprocwin_round7`:
  10 frames x 6 live foreign controls (IsWindow + IsWindowVisible) = 180 exchanges (1 for IsWindow, 2 for
  IsWindowVisible: the control and its top-level parent), each with a 1141-byte reply capacity (40-byte reply header +
  1101) instead of 70 KiB; after the owner destroys them, 10 frames x 6 controls (IsWindow, IsWindowVisible,
  GetWindowRect, IsWindowEnabled) = 6 exchanges (the first IsWindow of each); a handle above every issued one is asked
  each time; a destroyed top-level frame answers IsWindowVisible without a round trip. fx-wormsplay's own count (6
  controls the process destroyed, 0 exchanges) still passes.
- Limit: the ring holds the last 256 destroyed handles (own and foreign); an older one is asked of w32srv again and
  re-enters the ring. A w32srv that lost its checkpoint would restart its counter; the process's own windows would be
  gone with it (the same limit as fx-wormsplay's ring).

### 12.5 Merge fix found by the reruns

`tests/host/desktop/v3_test.c setting_changed` used 0x40 as an unknown SHELLSTATE value bit; fx-uismall (on the
integration line) made it `DESK_SHELLSTATE_PLAIN_NTFS` (`DESK_SHELLSTATE_VALUES` 0x8000007f), so the integration
line's own assertion failed. The test now uses 0x80, the first bit outside `DESK_SHELLSTATE_VALUES`.

### 12.6 Results (host, merged tree, one suite at a time, `nice -n 19`)

The worktree's `build/tools/ciuki-sdk` link was missing and the cached Wine upper PEs predated the merged record
(shell32.dll); the link was restored (to the integration worktree's SDK, as the other lanes have it) and the upper PEs
rebuilt with `scripts/win32/wine_upper.py cached-build` (32 PEs reproduce the record; the core-hash refresh it wrote
to `config/wine-upper.json` was reverted to the merged file).

| Suite | Result |
| --- | --- |
| i686 `ciuki-cc -O2 -Wall -Wextra -Werror -Wframe-larger-than=4096` of `sdk/win32/user32/{runtime,windows}.c`, `apps/w32srv/{registry,directory,protocol,main}.c`, `apps/desktop/{client,desktop}.c` | OK |
| `scripts/test/host_kernel_tests.sh --abi`; `gen_api_reference.py` and `--check` | PASS 4898 contract checks; no change to `docs/developer-api.md` |
| `user32.test_user32` (6) | OK: `TRACE fx-xprocwin round 7` (180 live exchanges of 1141 bytes, 6 for destroyed handles), `PASS fx-wormsplay` |
| desktop `test_v3` (5, whole file) | OK after 12.5 (rounds 2-6, fx-bksp, fx-q3keys) |
| desktop `test_window_model` (3) | OK (35 frames identical to a full redraw) |
| `dialogs.test_dialogs` | OK |
| `installers.test_xprocwin` (two H1 processes) | OK, `PASS xprocwin 49 checks` |
| installers: `test_installers` (10), `test_census_shell` (4), `test_census_wait` (31), `test_census_media` (52, 3150 s) | OK |
| Wine: `test_wine_help` (7), `test_help_render` (1), `test_installer_ui` (2), `test_syscolor_frames` (1), `test_wine_upper` (26, 1 skip: core PEs changed since the record) | OK |
| Wine: `test_help_deployment` | 7/8 as in rounds 1-6: the WinHelp (USER32) half passes; `FAIL real CHM viewer window` is the CHM half (its own directive) |
