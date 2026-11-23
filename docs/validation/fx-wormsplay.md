# fx-wormsplay — Worms Armageddon: intro off the screen, dead front-end clicks, hang after the crash

Directive `docs/directives/fx-wormsplay.md` (owner 2026-11-23 21:11, trial upd12q). Written
2026-11-23 22:30 CET. Host evidence only; no image was built from this state.

Evidence read in place (private, never copied):
`legacy/local/physical/upd12q/boot-000070-worms-2113.log` (boot 70, wa.exe pid 62, from line 27875),
the upd12n netlog `legacy/local/physical/unknown/net/boot-000057-70a5bc3c-9dd45af5641287f8.log`
(pid 34), the upd12n capture `legacy/local/physical/upd12n/games/shots/games.worms-intro.bmp`, and the
owner's installed Worms Armageddon 3.0 binaries in `legacy/local/backup-t23-20261121/` (wa.exe link
372468D1h, the one in the log; DXMfc.dll, DirectX2D.dll, MFC42.DLL), read with `objdump` only.

## What the log shows (pid 62)

| t (tick ms) | record | meaning |
| --- | --- | --- |
| 4305.4 | `create ... class=Afx:400000:0:7f00:1005:10001` 0,0-1024,768 | WAGame frame |
| 4306.4 | `create ... class=T17` | DirectX2D's window, 0,0-1024,768 |
| 4308.7 | `present_lease=grant ... mode=257`, `display phase=lease hwnd=33866 size=640x480x8` | the exclusive level is on WAGame |
| 4309.0 | `lease-expose hwnd=33866/33869 change=3 old=0,0-1024,768 new=0,0-1024,768` | both windows keep the desktop size |
| 4309.5 | `lease-expose hwnd=33870 change=1 new=-80,-77-640,480` | the intro dialog |
| 4321.7 | `lease-expose hwnd=33890 change=1 new=-5,-3-640,480`, `CreateDialog title="Worms Armageddon"` | main menu |
| 4330.7 | `CreateDialog ... result=24` | a click ended the main menu |
| 4331.6 | `create ... hwnd=33898 class=#32770 shown=0` + 6 controls | single-player screen: never shown, no placement, no focus |
| 4331.7-4337.1 | `[3d] ops`: 3.0/4.0/65535.63/65535.64 at ~350/s each | ~6 w32srv round trips per frame |
| 4337.1 | `close phase=request hwnd=33866 lease=1` | desktop close to the (disabled) WAGame frame |
| 4338.6 | `present_lease=revoke` | WAGame destroyed |
| 4339.2 | `crash ... eip=6fd1019a ... s=ff:0048347e` | wa.exe 483479h calls through a freed object |
| 4339.3 → end | `first-show ... window=32` (the crash dialog), `close again pid=62 window=28` x13, `keys ... window=28 key=esc app=T17` | the dialog never gets the focus; the keys go to the held program |

## 1. Intro and menus off the screen

- wa.exe 484200h creates WAGame with `CreateEx(WS_EX_TOPMOST, ..., WS_POPUP | WS_VISIBLE,` the desktop
  window's rectangle`)`. DirectX2D.dll takes the exclusive level on it (`display phase=lease
  hwnd=33866`) and sets 640x480x8.
- Every front-end screen centres itself with MFC 4.2 `CWnd::CenterWindow`: the owner's window
  rectangle, clamped to `SPI_GETWORKAREA` (right/bottom edge first, else left/top). With WAGame at
  1024x768 and a 640x480 work area this gives exactly the trial's numbers: intro (template 315,
  480x343 units = 720x557 px) (152,106) → (-80,-77); main menu (template 4939, 430x297 units =
  645x483 px) (190,143) → (-5,-3). The upd12n capture shows the same intro shifted up-left by
  80,77 (WORMS logo cut at the top, MicroProse lettering cut at the left): not a regression, present
  since the exclusive-window path existed (fx-t23lease 97dc3515b).
- Windows: DirectDraw leaves the exclusive window the size of the new mode. Wine 9.0
  `dlls/ddraw/ddraw.c device_parent_mode_changed`: `SetWindowPos(window, HWND_TOP, output rectangle,
  SWP_SHOWWINDOW | SWP_NOACTIVATE)`. Wine 10.0 `dlls/ddraw/tests/ddraw1.c test_coop_level_mode_set`
  (a conformance test that runs on Windows) checks `GetWindowRect(window) == ddraw_rect` right after
  `SetDisplayMode`, with WM_WINDOWPOSCHANGING/CHANGED and WM_SIZE delivered.
- With WAGame at 640x480 the centring gives (-40,-38) and (-2,-1), clamped to the work area's
  top-left. The work area under the lease was `{0, 24, 640, 480}` (the desktop's top bar, fx-startbar
  2c4a1a73a), which would put the screens 24 rows down. Windows 98 has the taskbar at the bottom
  (work area top 0), and the desktop's bars are not on a leased screen.
- Fixes:
  - `sdk/win32/ddraw/native.c dd_native_fullscreen_window`, called by `device.c set_mode` after a
    successful exclusive mode set (not with DDSCL_NOWINDOWCHANGES, not for the windowed shim):
    `SetWindowPos(HWND_TOP, 0, 0, w, h, SWP_SHOWWINDOW | SWP_NOACTIVATE)`; nothing when the window
    is already the mode's size and shown.
  - `sdk/win32/user32/system.c SPI_GETWORKAREA`: while a top-level window of the process holds a
    full-screen lease (`display.c u32_display_leased`) and the program set no work area, the whole
    leased screen. GetMonitorInfo's rcWork follows (it reads SPI 48).
- Not done: Wine also sizes the window at `SetCooperativeLevel(EXCLUSIVE|FULLSCREEN)` and back on
  `RestoreDisplayMode`; Worms needs neither (its frame already covers the desktop) and Half-Life's
  launcher windows are sized by the program; left as a conformance gap.

## 2. Main menu clicks; the screen that never came

- DXMfc.dll `CDXDialog::DoModal` (1000F61Eh) is MFC 4.2's: disable the owner, `CreateDialogIndirect`,
  `RunModalLoop(MLF_SHOWONIDLE)` (1000F476h): the dialog is shown only when
  `PeekMessage(NULL, 0, 0, PM_NOREMOVE)` finds the queue empty; `OnIdle` renders one frame each pass
  (wa.exe 4113D0h: after `CDxPalette::StepFade`, `SendMessage(0BFFEh)` and `CWnd::EnableWindow(TRUE)`,
  MFC42 ordinal 2642; then `CDXDialog::OnIdle` → CDXApp's renderer 10006708h, which starts with
  `GetCursorPos`).
- The main menu worked: shown, clicked, `EndDialog(24)`. The single-player dialog (template 4940)
  was created at 4331.6 and never shown: no `event=show`, no `lease-expose`, no desktop placement or
  focus. With no visible window the clicks went to WAGame (disabled by the modal loop) or T17, so
  nothing answered them.
- In the same period the process made ~350 window-server round trips a second (VirtualAlloc/Free of
  the 64 KiB reply buffer, CHANNEL_SEND/RECV, the transport's 1 ms sleep), about one per control of
  the closed main menu per frame: DXMfc asks `IsWindow`/`IsWindowVisible` about windows that no
  longer exist, and since fx-xprocwin (06ba8e1b2, merged after upd12n) USER asks w32srv about every
  handle it does not own (`foreign.c u32_foreign`, `runtime.c u32_directory_window`). Windows 98
  answers from USER's heap and Wine from its shared handle table (`dlls/win32u/handle.c`), with no
  server call. w32srv's handles only grow (`apps/w32srv/directory.c wr_new_id`), so a handle this
  process freed names no window again.
- Host replay (`tests/host/win32/user32/wormsplay_test.inc`, production USER, gdi32, DirectDraw and
  kernel queues): the DXMfc sequence above (fade-in enable, a desktop click on the main menu, MFC's
  `EndModalLoop` WM_NULL plus `EndDialog(24)`, hide/enable/activate/destroy, next screen with
  MLF_SHOWONIDLE, OnIdle asking about the closed screen's controls). The next screen is shown at its
  third pass. The trial's never-shown screen does **not** reproduce on the host; the difference is
  in what the fixture does not model (the real desktop, kernel and w32srv timing). Root cause not
  established from the log.
- Fixes and instrumentation:
  - `runtime.c u32_handle_retired`/`u32_handle_is_retired`: the last 256 handles this process
    destroyed answer as invalid windows (ERROR_INVALID_WINDOW_HANDLE, as w32srv answers) without a
    round trip. Host: 6 controls of the closed menu queried, 0 exchanges; w32srv has no record of
    them either.
  - `dialog.c u32_dialog_hidden_check`: one record per top-level dialog still hidden 3 s after its
    creation while its thread pumps: `[user32] dialog-hidden hwnd= ms= shows= skipped= style= owner=
    owner_enabled= idle_checks= found= last=` (ShowWindow calls, whether one found WS_VISIBLE already
    set, the PM_NOREMOVE idle checks since the dialog's creation, how many found a message, the last
    four messages found). At most 8 per process. The next trial run names the cause.

## 3. The hang

- The close: with the single-player screen invisible, the desktop's focus was WAGame. The desktop's
  close (Alt+F4 or the title button) posts `WM_SYSCOMMAND SC_CLOSE`; our DefWindowProc turned it into
  WM_CLOSE although the modal loop had disabled WAGame; MFC destroyed the frame and deleted its CWnd;
  wa.exe 483473h-48347Bh (`mov ecx,[712D8Ch]; call [eax+60h]`) called through the freed frame object:
  crash at 6FD1019Ah. Windows: a disabled window carries out no system command (Wine 10.0
  `dlls/win32u/defwnd.c handle_sys_command`: `if (!is_window_enabled(hwnd)) return 0;` before the
  WH_CBT hook). Fix: `windows.c DefWindowProcA`. Host: the close request to the disabled frame posts
  SC_CLOSE, no WM_CLOSE, the frame survives, the desktop gets the decline; enabled again, it closes.
- The wait: after the crash the kernel holds the faulting thread (tid 109: `blocked_ms` 2-11 s per
  record, no calls) until the crash dialog's Close, as Windows 98 holds a faulting program; its other
  threads (sound, timers) keep running. The crash dialog (window 32) opened as a background service
  notice (fx-lowdisk 3abe8971d: below the foreground, inactive) because a window had the foreground,
  and that window was the held program's own full-screen T17. The owner pressed Esc and Alt+F4
  against T17 (`close again` x13) behind a busy pointer; the dialog never got the focus. Windows 98
  shows the fault dialog over the faulting program. Fix: `apps/desktop/shell.c internal_open`: the
  crash dialog of a process that owns the foreground window opens in front with the focus; a crash of
  a background program still opens behind the foreground. Host: `hang_close_test.h` 5c;
  `v3_test.c` crash case updated (the crashed program had the foreground).

## Host evidence (2026-11-23, this worktree)

| command | result |
| --- | --- |
| `nice -n 19 python3 -m unittest tests.host.win32.user32.test_user32` | 6 tests OK |
| `nice -n 19 python3 -m unittest tests.host.win32.ddraw.test_ddraw` | 28 tests OK |
| `nice -n 19 python3 -m unittest tests.host.test_lease_input` | OK |
| `nice -n 19 python3 -m unittest tests.host.win16.test_apps` | 13 tests OK |
| `nice -n 19 python3 -m unittest tests.host.win32.dialogs.test_dialogs` | 41 tests OK |
| `nice -n 19 python3 -m unittest tests.host.win32.input.test_input` | 7 tests OK |
| `nice -n 19 python3 -m unittest tests.host.win32.formats.test_xf2_icons` | 6 tests OK |
| `nice -n 19 python3 -m unittest tests.host.win16.test_ui` | 13 tests OK |
| `nice -n 19 python3 -m unittest tests.host.desktop.test_desktop.DesktopTests.test_shell_launcher` | OK (5c PASS) |
| `nice -n 19 python3 -m unittest tests.host.desktop.test_window_model` | 3 tests OK |
| `nice -n 19 python3 -m unittest tests.host.desktop.test_v3.DesktopV3Tests.test_production_presenter_adapter ...test_hlmode_transient_and_terminal_lease_replies` | 2 tests OK; its 42 frames equal `v3-goldens.json` |

Key host trace lines (`build/host/win32/user32/trace.log`):

```
TRACE fx-wormsplay cooperative window after SetDisplayMode(640,480,8): 0,0-640,480 WM_SIZE=1 last=640x480
TRACE fx-wormsplay work area under the lease: 0,0-640,480
TRACE fx-wormsplay intro dialog centred on WAGame: 0,0-720,557
TRACE fx-wormsplay main menu: shown at pass 2, result 24 after 1 commands
TRACE fx-wormsplay 6 controls of the closed main menu queried: 0 window-server exchanges
TRACE fx-wormsplay single-player dialog: shown at pass 3 (0 = never), busy messages 2: 0000 0000
TRACE fx-wormsplay close request to the disabled frame: WM_CLOSE=0 alive=1 declined=1
```

Before the DirectDraw fix the same case read `0,0-1024,768 WM_SIZE=0` (first run, export table
without GetWindowRect: the old behaviour).
