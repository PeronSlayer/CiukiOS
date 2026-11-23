# fx-xprocwin: USER32 queries and operations on other processes' windows

Directive `docs/directives/fx-xprocwin.md`. Base `wt/beta-img53L` at `778630a60`, worktree `wt/xprocwin`, host work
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
