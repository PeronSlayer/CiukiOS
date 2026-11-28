# fx-deskfocus: pointer state across activation changes inside one application

Directive `docs/directives/fx-deskfocus.md`, 2026-11-27. Design: `docs/design/win32-personality-contract.md`,
"Amendment fx-deskfocus" (sources, model table). Host evidence only: no QEMU, no image, nothing on the trial
machine. Exact commands and exit codes: `build/codex/deskfocus-report.md`.

## Defect

`desk_focus` (`apps/desktop/input.c`) called `desk_v3_pointer_release` on every focus change, also between two windows
of the same program. The release sends the holder `DESK_V3_POINTER_STATE` 0, so USER dropped `u32_capture`
(WM_CAPTURECHANGED) and the desktop dropped the clip, relative and hidden pointer. Windows keeps a capture while
activation stays in the owning thread input (Wine 10.0 `server/queue.c set_foreground_input` resets only the clip and
only when the foreground thread input changes; the capture is per thread input and unaffected). Worms worked only
because it activates its match window before `SetCapture`; an installer with a child dialog, a launcher/options
window, an MDI program or a drag that opens a window lost its capture or its hidden/relative pointer.

## Change

- `apps/desktop/input.c pointer_survives`: the state is kept when activation moves to a window of the holder's
  process; released for another process, an internal window, the desktop/taskbar, Alt+Tab, Start menu, and when a
  modal window disables the holder. DOS exclusive-mouse holders keep their own policy.
- `sdk/win32/user32/input.c u32_pointer_state_lost` (called from `desktop.c`): a state the desktop reduced or released
  itself resets USER's ClipCursor record (GetClipCursor reports the screen; a stale rectangle used to be re-sent with
  the next unrelated SetCapture), and ends the relative/exclusive records when RELATIVE is gone.
- No ABI, syscall or message number added.

## Audit of the sites that drop pointer state

| Site | Event | Verdict |
| --- | --- | --- |
| `input.c desk_focus` | any activation | fixed (above) |
| `input.c` `CIUKI_INPUT_RESYNC` | console changed hands | unchanged, not a Windows notion |
| `shell.c` Start menu open (`desk_menu_open`) | Start menu belongs to the taskbar | unchanged (release is right) |
| `shell.c switcher_open/switcher_step`, Tab | Alt+Tab | unchanged (release is right) |
| `shell.c` Ctrl+Alt+Del, `logon.inc`, `win32_native.c` restart | secure desktop, restart | unchanged |
| `shell.c` crash/notice dialog in front | another (shell) application | unchanged |
| `client.c` client drop | window destroyed | unchanged (Wine `thread_input_cleanup_window`) |
| `client.c v3_revoke` | holder's own mode change | already kept by fx-wormsupd12u |
| `client.c` POINTER request from another window of the program | replaces the single desktop pointer state | unchanged |
| minimise/hide of the holder | Wine releases nothing | now kept (follows from the `desk_focus` fix) |

## Host evidence

See the report for the commands. `tests/host/desktop/v3_test.c deskfocus_pointer_state` and
`tests/host/win32/user32/user32_test.c` ("fx-deskfocus USER"). `input_and_lease` (existing) asserted the old release
on a same-program focus change and was updated to the new behaviour.

## Cases for the lead's QEMU/acceptance runs

1. Worms Armageddon: front end -> match (WAGame/Worms2) and back; capture and pointer unchanged from upd12u.
2. An installer with a child dialog or a program with a separate options/launcher window: press and hold in one
   window, activate a second window of the program through its own code, release: the button-up reaches the first.
3. Half-Life / Quake III with a hidden relative pointer: open the console or an options window of the same program;
   the pointer stays hidden and relative.
4. The same programs with Alt+Tab, Ctrl+Esc and a click on the taskbar: pointer free, mouse works on the desktop.
5. A modal message box over the capturing window: capture released.

## Round 2: thread input instead of process

- `apps/desktop/input.c same_thread_input`: windows share the input state when they have the same
  `v3_win32_tid` or their threads are in one attachment group of the desktop's `desk_thread_inputs` (also across
  processes); a window without a reported thread falls back to the process. `desk_pointer_sharing_changed`
  (called from the DESK_V3_THREAD_INPUT handler in `client.c`) releases the state when a DETACH/REMOVE ends the
  sharing between the holder and the focused window.
- `sdk/win32/user32/input.c u32_activate_thread`: the deactivation of the focused window clears capture and clip
  only when the activated window's thread (DESK_V3_ACTIVATE index) is not the same thread input.
- Tests: `tests/host/desktop/v3_test.c deskfocus_thread_input` (same thread kept; another thread of the process
  released; attached kept; DETACH released at once and at the next activation; cross-process attach kept, detach
  released; missing thread id falls back to the process) and `tests/host/win32/user32/user32_test.c`
  ("fx-deskfocus round 2 USER").
- Extra QEMU/acceptance cases: a program with a helper-thread window (activation of the helper window releases the
  capture; AttachThreadInput keeps it); Worms/Half-Life/Quake III as in the round 1 list (no thread change expected).

## Round 3: dormant capture per thread input, WM_ACTIVATEAPP and lease per thread

- `apps/desktop/input.c`: `desk_pointer_input_foreground`, `desk_pointer_same_input`, `desk_pointer_wake`
  (called from `desk_focus` and after an ATTACH), `desk_same_app_thread` (DESK_V3_ACTIVATE's same-application word,
  the "left application" pid, `c_lease_wanted`), `lease_keeps_activation` (the lease is kept when activation
  stays in the holder window's thread). `client.c`: DESK_V3_POINTER from a window whose thread input is not the
  foreground one is accepted and kept in the client record until its input is foreground; one state per thread
  input; `v3_revoke_keep_pointer` follows the holder's thread input.
- `sdk/win32/user32/input.c`, `internal.h`, `runtime.c`, `w32r4_ports.c`, `windows.c`: `u32_thread.dormant_capture`
  and `app_active` (WM_ACTIVATEAPP per thread), `u32_capture_of`, `capture_wake`, `capture_for`.
- Sources: Wine 10.0 `server/queue.c:3868`, `:1395`, `:1816-1842`, `:650`; `dlls/win32u/input.c:1962-1985`;
  `dlls/wined3d/device.c:5599`; `defwnd.c:2603`; Microsoft Learn SetCapture. See the contract, Round 3.
- Tests: `tests/host/desktop/v3_test.c deskfocus_round3` (dormant accepted; woken by activation and by a click;
  one state per thread input; lease: another thread revokes, same thread and attached threads keep; WM_ACTIVATEAPP
  word per thread) and `tests/host/win32/user32/user32_test.c` ("fx-deskfocus round 3 USER": dormant capture,
  GetCapture, ReleaseCapture, desktop drop, WM_ACTIVATEAPP per thread).
- Extra QEMU/acceptance cases: a program that calls SetCapture from a helper-thread window while the main window is
  foreground (capture dormant, effective after the main thread's window is deactivated and the helper's activated;
  GetCapture shows it only from that thread); a full-screen DirectDraw program with a second window created from
  another thread (activating it now ends the exclusive mode, as on Windows); Worms, Half-Life, Quake III (their
  thread layout is not verified on the guest; no change expected if each uses one thread).

