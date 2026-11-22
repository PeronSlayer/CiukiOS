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
