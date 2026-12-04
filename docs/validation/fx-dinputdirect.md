# fx-dinputdirect: mouse input straight to the full-screen game

Status: host-tested on 2026-11-18. The T23 records to check are at the end.

## Problem

fx-q3perf4 (report section 3) found the cost. During a leased full-screen game the desktop served about 250 channel messages per second, one per mouse event. For each event the desktop ran a full loop turn, then sent the program two messages: `DESK_V3_RELATIVE_EVENT` (the raw delta for DirectInput) and `DESK_MOTION` (the client position for USER). `[3d] cpu desktop_us` had a median of 186 ms/s during Quake III.

## Sources

- **Windows 98 / DirectX.** DirectInput's exclusive foreground cooperative level gives the program the mouse while it is in the foreground; "Windows stops monitoring the mouse". For a full-screen program the recommended level is `DISCL_EXCLUSIVE | DISCL_FOREGROUND`, and the device is unacquired when the window moves to the background.
  - [Cooperative Levels](https://msdn.microsoft.com/en-us/library/ee416848(v=vs.85))
  - [IDirectInputDevice8::SetCooperativeLevel](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417921(v=vs.85))
  - [DirectX 6 SDK: Cooperative Levels](https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/dinput_01f8.htm)
  - [Step 3: Setting the Mouse Behavior](https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/dinput_2v1w.htm)
- **Windows 98 data path.** Mouse data goes from the mouse VxD to DINPUT and to USER's raw input queue. The shell is not involved.
- **Wine (`dlls/dinput/mouse.c`).** Wine keeps two outputs: raw deltas for the device, and cursor positions for USER. It refuses an exclusive background level for the mouse and keyboard.

## Design and decisions

**Kernel (`src/kernel/proc/lease_input.c`).** The session desktop arms a route with the new devctl `INPUT_LEASE_ROUTE` (`abi.h`, `struct ciuki_input_lease`, 80 bytes) on its own input grant.

The kernel arms only when all of these hold:
- the caller is the active session desktop (`grants_display_pid`) and the grant is not the trusted one;
- the holder is a live Win32 process of the same session (`security_same`);
- the holder owns the active present lease (`display_present_holder`, new in `display_present.c`);
- the trusted console is not active and no DOS full screen runs.

While armed, `drivers/i8042.c` `enqueue` hands these events of the merged native queue to the route, never under the trusted console:
- relative X/Y motion;
- the wheel and the horizontal wheel;
- the left, right and middle buttons.

Each event is stored in the form the desktop produced:
- **Motion:** a raw delta for DirectInput (only when the program asked for a relative pointer), then the client position. The position uses the desktop's own integer arithmetic: Control Panel speed with remainders, the screen clamp and the `DESK_V3_CLIP` clamp (`drivers/pointer_track_core.h` `ptrack_apply`, the same code the hardware cursor uses).
- **Buttons:** with the left-handed swap applied.
- **Wheel:** as the desktop routed it.

The queue holds 1024 records (about 2.5 s at 100 Hz). On overflow the oldest records are dropped and counted. The holder's Win32 waits are woken through device work (`w32_changed_wake`), and `w32_service_ready` reports pending records.

**What stays on the desktop path.** Keys (switch keys, keyboard layouts and dead keys, accessibility), extra buttons 4 and 5, and absolute tablets.

**Disarm.** The kernel disarms itself, at once, on:
- the secure attention sequence (`input_secure_domain`);
- the lease revoke, which also covers the holder's exit (`display_present.c` `revoke`).

Records not yet read are dropped. The desktop's next `INPUT_LEASE_ROUTE` call returns the kernel's final position, remainders and buttons, so the desktop pointer continues from where the game left it.

**Desktop (`apps/desktop/input.c` `desk_lease_route_tick`, called once per loop turn).** The desktop arms the route only while every one of these holds:
- the lease holder is focused and owns the captured pointer window (`DESK_V3_CAPTURE`: DirectInput exclusive, or SetCapture), which is not modal-blocked or minimised;
- no shell overlay, logon gate, power dialog, drag, routed popup button, screen saver, console pointer or pointer trails is active.

Any change ends the route and takes the kernel's state back. The route is renewed only when what the kernel applies changes. A refusal is not retried every turn.

**USER (`sdk/win32/user32/desktop.c` `lease_input_drain`).** Each pump reads the routed records, but only while a window of the program holds the lease and the pointer is exclusive or captured. The records are dispatched as the same `RELATIVE_EVENT`/`MOTION`/`BUTTON` packets the desktop sent, so DirectInput (`directinput.c` `receive`, which already pumps through `CiukiUserInputPump`) and the `WM_*` queue behave exactly as before.

**Parity kept.** Like today, under exclusive DirectInput USER still receives client positions. Windows stops generating mouse messages in that mode. Removing them would be a separate change. (Done by fx-q3cin, 2026-12-04: see `docs/validation/fx-q3cin.md`.)

## Tests (host)

| Test | What it shows |
| --- | --- |
| `tests/host/lease_input_test.c` (`test_lease_input.py`), production i8042 queue + `lease_input.c` | Authority (non-holder, no lease, bad size or speed, trusted console). 100 PS/2 packets give 0 events in the desktop's queue and 200+200 records with exact raw sums and the clamped position. Buttons with swap, USB wheel. Keys still reach the desktop. Revoke returns the next motion to the desktop and the final state. Secure attention disarms first. The desktop's disarm. |
| `tests/host/security/logon_service_test.c` (`test_logon.py`) | `INPUT_LEASE_ROUTE` through `grant_input_devctl`: the session desktop reaches it, a wrong size is refused, the trusted logon UI's grant never routes. Policy census mapping added. |
| `tests/host/desktop/v3_test.c` `lease_route_tick_test` (`test_v3.py`) | Armed once for the captured lease holder, no call per turn, Alt+Tab revoke disarms and adopts the kernel's position, a refusal is not retried. |
| `tests/host/win32/user32/user32_test.c` (`test_user32`) | Routed records give DirectInput's raw delta, `WM_MOUSEMOVE` at the client position and the button messages, with zero desktop messages. No read happens without a lease. |
| `scripts/test/host_abi_tests.sh` | `ciuki_input_lease` layout, constants, devctl numbers distinct. |

## T23 records

- `[input] lease route=armed holder=<game pid> relative=1 clip=… speed=…` when play starts, and `route=disarmed … reason=desktop|revoke|secure delivered=… lost=…` when it ends. `lost` should be 0 in normal play.
- `[desktop] lease … inputs=` near 0 during play (keys only), with `holder_msgs` no longer about 250/s.
- `[3d] cpu desktop_us=` far below the earlier median of 186 ms/s.
- Mouse look in Quake III is as before or smoother. Alt+Tab, Ctrl+Alt+Del and quitting return the pointer to the desktop at the game's last position.
