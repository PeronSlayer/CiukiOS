# fx-aboutui: ShellAbout and every program's About (2026-11-19)

Host evidence only (no QEMU, no hardware). Every program's About opens the desktop's one About window with the
program's own name, text and icon. Native programs ask through libdeskui (`du_about`), Win32 programs through
shell32 `ShellAboutA/W`.

## Sources (fetched 2026-11-19)

| Document | URL | Used for |
| --- | --- | --- |
| Microsoft, *ShellAboutW function (shellapi.h)* | https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shellaboutw | signature `int ShellAboutW(HWND, LPCWSTR szApp, LPCWSTR szOtherStuff, HICON)`; `szApp` text for the title bar with `#` separating the title-bar part from the first line of the dialog; `szOtherStuff` shown after the version and copyright text; returns TRUE on success, FALSE on failure (GetLastError) |
| Wine, `dlls/shell32/shell32_main.c` (ShellAboutA/W, AboutDlgProc) | https://gitlab.winehq.org/wine/wine/-/blob/master/dlls/shell32/shell32_main.c | the A/W split (ANSI in code page 1252), the `#` split, the empty-name fallback |
| Windows 98 Resource Kit, chapter 27, table 27.1 | `build/rskt` (local, read-only) | About / System Information (MSInfo) split that the window keeps |

## Protocol (numbers)

One new desktop wire message (round 4, `DESK_V3_ABOUT_CLOSED` = **119**; 118 is `DESK_SCROLL` of the deskaccel lane), no new
syscall, no new ABI record:

* Native: `DESK_LAUNCH` (existing, shell version, opcode unchanged), title `about`, argument `""` (CiukiOS) or
  `"<name>[\n<text>]"` (name 1..63 bytes, text at most two lines, 99 bytes, whole argument at most `DESK_ARG_MAX`
  = 160). The v2 parser lets the line feed through for the title `about` only; `desk_about_argument_valid`
  refuses control bytes, an empty or over-long name and invalid UTF-8 with `-EPERM` (no About opened).
* Win32: v3 `DESK_LAUNCH` with the argument `"ciukiabout:<name>[\n<text>]"` (`about:` stays NetSurf's URL
  scheme); the v3 parser accepts line feeds in this argument only and gives it the title `about`.
* Win32 `hIcon` (owner decision 2026-11-19: ShellAbout like Windows, a non-NULL `hIcon` is shown in the header): user32
  sends it just before the request as the existing `DESK_V3_WINDOW_ICON` with the size field `32 | DESK_V3_ICON_ABOUT`
  (`0x120`, one 32 x 32 ARGB surface); the desktop keeps it as a one-shot icon of that window (`about_icon_pending`) and the
  same window's next About request uses it and drops it (any other About request drops it unused). The window's own
  icons are not touched. No new message number; `protocol.c` accepts exactly size 0/16/32 and `0x120`.
  `CiukiShellAboutA/W` take the `HICON` as a fourth argument (stdcall 16 bytes, `scripts/win32/shell.py`).
* Blocking return (lead decision, round 4): `DESK_V3_ABOUT_CLOSED` = 119, server to client, empty payload, window and
  generation zero, header request = the token of the `ciukiabout:` request it closes. The desktop keeps one waiter (the
  connection and token of the request that opened or retargeted the About window: `about_wait_peer`/`about_wait_token`) and
  sends the message once, after the request's RESULT, when that window closes for any reason (OK, close button, Esc, its
  owner closing, a connection-scoped takeover by another request, which tells the previous waiter at once). A connection that
  goes is forgotten, not told; a refused request registers no waiter. user32 (`about_wait`, `shell_integration.c`): disables
  the owner window as `DialogBox` does, then runs a nested loop (`PeekMessage`/`DispatchMessage` and
  `MsgWaitForMultipleObjectsEx`) until the token's close is seen, the desktop connection ends, the process exits or `WM_QUIT`
  arrives (re-posted); then it re-enables the owner and returns TRUE. A close that arrives before the wait is registered (inside
  the request) is kept in a small ring and found at once. Rows: `tests/host/abi_layout_test.c` (`DESK_V3_ABOUT_CLOSED == 119`,
  `DESK_V3_ICON_ABOUT == 256`), `tests/host/desktop/v3_test.c` (parser direction/length/fields, `about_closed` scenario).
* `hWnd` NULL carries `hIcon` in the request itself: the v3 `DESK_LAUNCH` `ciukiabout:` request accepts one attached 32 x 32
  surface (`protocol.c`; any other size refuses the packet), kept as the one-shot icon of that request (`about_icon_pending`
  with `window_id` 0) and shown in the header whatever the owner (Windows draws the given icon regardless of the owner). A
  window's request still sends the icon just before it as `DESK_V3_WINDOW_ICON` `0x120`.
* `struct du_ui` grows by one pointer (`about_open`, appended last, 271292 -> 271296 bytes on i686;
  `tests/host/abi_layout_test.c` rows added).
* `ciuki_devices_info` version 3 (call 76, `CIUKI_SYS_DEVICES`, unchanged number): see
  `2026-11-19-aboutui-cpuid.md`.

## Windows 98 behaviour kept, and the differences (deliberate)

* Modal to the owner (owner decision 2026-11-19): the About window is **owned by the asking window** (`hWnd`'s top-level
  window, or the native program's window): the desktop's modal rule (`desk_modal_target`) disables the owner, a click on
  it flashes the About window and brings it forward, the About window is centred on its owner inside the work area, has
  no task button of its own, and is dropped when its owner closes (Windows destroys owned windows with their owner). `hWnd`
  NULL (or a request without a window) opens an unowned About window.
* `hIcon`: a non-NULL, valid icon is shown in the header (see above); a NULL or invalid handle shows the icon of the asking
  window (its own 32 x 32 icon, else the program's Tango icon), where Windows shows its default icon.
* Like Windows, the call returns TRUE when the user closes the About window (nested message loop, owner disabled);
  FALSE with the error of the desktop's refusal when the request is not accepted. Native `du_about` callers (libdeskui) still
  return when the request is sent; the desktop keeps their window modal.
* The window also carries the system summary (processor, memory, display, sound, network, disk, up time) and the
  System Information button, which Windows' ShellAbout shows as free memory and the user name only.
* One window: a second request retargets the open window (and returns to its General page) and its owner; a plain About
  clears the owner; closing it forgets the program, so the next plain About is CiukiOS's own.

## Tests

`tests/host/win32/shell/test_about.py` (shell32 forwarding, export wiring), `tests/host/win32/user32/g18_test.inc`
`test_shell_about` (argument builder, limits, UTF-8/UTF-16, delivery through the v3 parser, refusal, the blocking wait:
return only after the close, dispatch while the owner is disabled, hWnd NULL with the icon surface, wait ended by the connection),
`tests/host/desktop/v3_test.c` (`about_closed`), `tests/host/desktop/about_ui_test.c` (v3 wire, v2 protocol refusals, program About), `about_facts_test.c`
(`about_app_parse`), `tests/host/win32/tapi/test_tapi.py` (Phone Dialer imports `ShellAboutA` from shell32), the
`du_about` call sites of the accessories, games and tools (host suites per program) and the frame goldens
(`en`/`it` x 640x480/800x600/1024x768, Ciuki Blue, Platinum, Windows Standard, High Contrast Black, DPI 120 and 144).
