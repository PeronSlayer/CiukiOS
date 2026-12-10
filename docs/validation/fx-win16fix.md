# win16fix: the Worms Armageddon InstallShield stub crash (upd12f) — nested hit tests

Date: 2026-11-20. Lane: WIN16 AREA blocker under `docs/directives/fx-gap61.md` (in git history). Host evidence only (the Win16
host's portable fixture and the production user32 fixture); QEMU and the trial machine stay with the lead. This is
the Windows 3.x/9x Win16 subsystem (one Win16 group, USER/GDI through user32/gdi32); Windows NT's NTVDM/WOW is not
involved. Earlier work on the same CD (fx-wormsw16, fx-wormsinst, fx-inst-win16/instwin16b) is not redone here.

## What the trial machine shows (upd12f `worms-2214.log`)

`D:\Install\install.exe` (the CD's 16-bit InstallShield stub, window classes `LgoBitmapCls`, `ISBarCls`,
`InstallShieldSetup30`) runs as Win16 host pid 73, draws its "Setup is preparing the InstallShield Wizard" dialog and
its logo window, enters its message loop, and then:

- line 4503: `[win16] fault pid=73 tid=98 cs=0087 ip=00000008 ... thunk=USER.107 ... vector=13 error=00000782`
- line 4504: `[win32] win16 crash pid=73 tid=98 code=0007820d ip=0008 address=00000000`
- lines 4503-4524: 20 `[win16] fault` records in all, alternately `USER.107` (DefWindowProc, ip 0008) and `USER.135`
  (GetWindowLong, ip 00b0), stack pointers 0x4a bytes apart from `sp=4e0a` up to `sp=56c0`, ending with
  `USER.73`, `USER.111` (SendMessage) and `USER.114` (DispatchMessage);
- line 4525: `[win32] win16 host-stop reason=win16-execute:3221225477:is5 module=install.exe pid=73`
- line 4526: `[win32] is5 path=fallback ...`, and the native `is5boot.exe` takes over.

`cs=0087` is the host's thunk segment; error code 782h is the IDT slot of the host's API trap (INT 0F0h), so each
record is one 16-bit API call still in flight when the group was stopped: the stack of nested levels, innermost
first. Each level is the stub's `LgoBitmapCls` window procedure (a 0x4a-byte frame) entered again from inside its
own `DefWindowProc`.

## Root cause (two defects of one class: unbounded re-entry of a window procedure)

1. **user32 hit-tested mouse input inside a USER call.** A desktop request (`u32_wire_token`, e.g. the
   `DESK_SET_CURSOR` of `SetCursor` that `DefWindowProc(WM_SETCURSOR)` makes) waits for its answer by pumping the
   desktop channel. Every mouse packet read there went through `u32_input`, which hit-tests the window under the
   pointer with `WindowFromPoint` → `point_transparent` → `SendMessage(WM_NCHITTEST)`, a synchronous call of the
   window procedure. The procedure called `DefWindowProc`, which made a request, which read the next mouse packet:
   one nested level per queued pointer event. Windows hit-tests when the receiving thread *retrieves* the hardware
   message, and a thread blocked inside a call receives only sent messages: Wine 10.0 `dlls/win32u/message.c`
   `peek_message` → `process_hardware_message` → `process_mouse_message` → `window_from_point`
   (`dlls/win32u/window.c`, which sends `WM_NCHITTEST`).
2. **The USER bridge counted API scopes against the callback-level bound and ended the group.** `w16ui_begin`
   compared every scope (the export, its `SendMessage`/`DefWindowProc` scope, the callback scope: three per level)
   with `W16UI_DEPTH` (32, the contract's "32 nested callback levels per task",
   `docs/design/win16-subsystem-contract.md` Bounds). The 11th level already failed, and the failure was fatal
   (`win16-callback-depth`, group dying, every in-flight level faulted). Wine 10.0 declines a level past
   `MAX_WINPROC_RECURSION` (64) by returning 0 to the sender and goes on (`dispatch_win_proc_params`).

Reproduced on the host with the real stub (`CIUKI_APP16_REENTER=40`, the nested `WM_NCHITTEST` delivered from
`USER.107`): the old code gives the trial machine's exact signature (`win16-api-service at 0087:0008 vector 13 error
782` and `0087:00b0`, `win16-group-dying`), see the report's negative controls.

## Decisions

- **user32 (`sdk/win32/user32/desktop.c`)**: while a thread waits inside a desktop request
  (`u32_thread.request_wait`), its `DESK_MOTION`/`DESK_BUTTON` packets stay in its pending-event queue in arrival
  order and are converted (hit test, `WM_SETCURSOR`, DirectInput notification) at the next pump after the call;
  held pointer motion of the same window is coalesced at the queue's tail (Windows keeps one `WM_MOUSEMOVE`), so a
  long wait cannot fill the 256-event queue. Keys and every other event are unchanged. Applies to every Win32
  program, not only Win16 hosts.
- **USER bridge (`sdk/win16/ui`)**: nested 32→16 callback levels are counted in `w16ui.callback_depth` against
  `W16UI_DEPTH` (32); API scopes have their own runaway guard `W16UI_SCOPES` (4×32+16). A level past 32 is not
  entered and its sender gets 0 (Wine semantics); the group goes on. The production host logs it once:
  `[win32] warning check=win16-callback-depth:8 module=PROGRAM pid=P tid=T`.
- **Message conversion (Wine 10.0 `dlls/user.exe16/message.c`)**: a message number the table does not list passes
  unchanged in both directions (`WINPROC_CallProc16To32A` / `WINPROC_CallProc32ATo16` `default:` cases, wParam
  zero-extended / truncated) instead of failing the call; a listed Win32-only message (32-bit pointer or structure)
  sent or posted by 16-bit code is declined with 0, and GetMessage/PeekMessage of a Win16 task pass over such a
  message instead of failing.
- **Host fault record (`sdk/win16/host/main.c`)**: the former `w32_diag("win16","runtime",...)` event was dropped by
  the kernel's diagnostic filter, so the trial log had no cause. It is now a `warning` record naming the stopped
  step, the bridge's reason and its error: `[win32] warning check=STEP:REASON:ERROR module=PROGRAM pid=P tid=T`.

## Sources (read this session)

- Wine 10.0 (tag `wine-10.0`): `dlls/win32u/message.c` (`MAX_WINPROC_RECURSION` 64, `dispatch_win_proc_params`,
  `peek_message`, `process_hardware_message`, `process_mouse_message`), `dlls/win32u/window.c` (`window_from_point`
  sends `WM_NCHITTEST`), `dlls/user.exe16/message.c` (`WINPROC_CallProc16To32A`, `WINPROC_CallProc32ATo16`), from
  https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/.
- `docs/design/win16-subsystem-contract.md`, Bounds row (32 nested callback levels per task).
