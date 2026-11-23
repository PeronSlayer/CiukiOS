# fx-q3keys: keys held in Quake III after their release (upd12o)

Directive: `docs/directives/fx-q3keys.md` (owner, 2026-11-23, playing Quake III on the trial
machine: "i tasti della tastiera rimangono incantellati di nuovo"). Host evidence only; the T23
confirmation is the lead's. Report: `build/codex/fx-q3keys-report.md`.

## What the trial log shows (read in place, nothing copied)

upd12o, boot 63, `quake3.exe` pid 113 (the demo, `Q3 1.11`):

| Record | Meaning |
| --- | --- |
| `[input] lease keys holder=113 presses=46 releases=46 repeats=25 coalesced=0 held=0 overruns=0 resyncs=0 overflow=0 forgotten=0` | the kernel saw every key go up; no device byte or queue record was lost |
| `[input] lease route=disarmed holder=113 reason=revoke delivered=7485 lost=0` | the routed mouse lost nothing |
| `[desktop] lease keys pid=113 folded=0 evicted=0 resynced=0 released=0` | the desktop's transport to the game folded, evicted and owed nothing |
| `[win32] warning check=buffer-overflow module=dinput.dll pid=113` (once, during the level load) | the DirectInput **mouse** buffer overflowed; no `-kept-transition` or `-key-release-*` note followed, so no button or key record was at risk |

Every stage that counts said the release went through, so the loss was in a stage that did not
count: the desktop shell's keyboard shortcuts.

## Root cause

`apps/desktop/shell.c` `desk_shell_key` swallowed the **release** of Space, S, M, Tab, Esc, F4 and F6
whenever `d->sh.alt_used` was set:

```c
if (!value && (code == DU_KEY_TAB || ... || code==0x32 || code==0x1f) && d->sh.alt_used) return 1;
```

The rule meant "after Alt+Tab, when Alt is let go before Tab, Tab's release is not the program's".
But `alt_used` is cleared only by the next Alt **press**: after any Alt shortcut (Alt+Tab, Alt+F4,
Alt+Esc, Alt+F6) it stays set for as long as Alt is not pressed again. From then on the program
received the press of each of those keys and never its release. In Quake III (demo `default.cfg`):
Space `+moveup`, S `+back`, Tab `+scores`: the player kept jumping, walking backwards, the score
board stayed up. Quake III ignores a key-up it has no down for and keeps a key down until its own
key-up (`cl_input.c` `IN_KeyUp`, `win_wndproc.c` `MapKey`), so nothing later repairs it.

The same rule inside the Alt block swallowed these releases while Alt was still held once an Alt
shortcut had been used in that hold (Alt held for `+strafe`, Alt+Esc, then S).

Host reproduction on the unfixed tree (`tests/host/desktop/v3_test.c` `q3keys_stale_alt`, the
trial's 46 presses, 46 releases and 25 autorepeats after one Alt+Tab into the game):

```text
fx-q3keys: key 0xf presses=3 releases=0 left down
fx-q3keys: key 0x1f presses=4 releases=0 left down
fx-q3keys: key 0x32 presses=3 releases=0 left down
fx-q3keys: key 0x39 presses=4 releases=0 left down
```

**Not a regression of upd12o.** The rule is in upd12n (`dc66d4e46`) unchanged. It was introduced for
Tab and F4 by `fbb318124` (2026-10-12, the desktop shell), extended to Space and Esc by `72f15f45a`
(2026-10-15, f2-67) and to F6, M and S by `fc28f54f4` (2026-10-23, G4). Whether a session shows it
depends only on whether an Alt shortcut was used before playing without a later Alt press; the
earlier fixes (fx-gamekeys, fx-dinputdirect, fx-inputlat, fx-keys2) worked on other stages.

## Reference behaviour and sources

- Microsoft Learn, WM_KEYUP: "Posted to the window with the keyboard focus when a nonsystem key is
  released"; WM_SYSKEYUP likewise for system keys.
- Wine 10.0 `server/queue.c` `queue_hotkey_message` (local tree `build/external/wine-10.0`): a
  registered hot key consumes only `WM_KEYDOWN`/`WM_SYSKEYDOWN` (`if (msg->msg != WM_KEYDOWN &&
  msg->msg != WM_SYSKEYDOWN) return 0;`); the key-up goes on to the focus window.
- Windows 98 Resource Kit, Appendix G (`build/rskt/wrkappg_1.htm`, `wrkappg_2.htm`): lists the Alt+Tab,
  Alt+Esc and Alt+Space shortcuts; it says nothing that would keep a key's release from the program.
- DirectX 6 SDK, "Buffered and Immediate Data"
  (techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/dinput_0p4k.htm): "If the buffer overflows,
  new data is lost"; "the default size of the buffer is zero". Microsoft Learn,
  IDirectInputDevice8::GetDeviceData: DI_BUFFEROVERFLOW means the returned data "has been truncated".
- Wine 10.0 `dlls/dinput/device.c` `queue_event`: from an overflow on, every event is dropped until
  the program reads (`This->overflow`).
- id Software, Quake III Arena GPL source (1.32; the demo's 1.11 binary has the same strings:
  "Initializing DirectInput...", "Falling back to Win32 mouse support...", "Sys_QueEvent: overflow"):
  `code/win32/win_input.c` (`DINPUT_BUFFERSIZE 16`, `DISCL_EXCLUSIVE | DISCL_FOREGROUND`,
  `IN_DIMouse` reads one record per `GetDeviceData` call, `DIMOFS_BUTTON0` gives `K_MOUSE1`, then
  `GetDeviceState(sizeof(DIDEVICEOBJECTDATA))`), `code/win32/win_wndproc.c` (`MapKey` from scan code
  bits 16-23 and extended bit 24; WM_KEYDOWN/WM_SYSKEYDOWN and WM_KEYUP/WM_SYSKEYUP; everything ends in
  `DefWindowProc`), `code/win32/win_main.c` (`Sys_GetEvent`: PeekMessage(PM_NOREMOVE), GetMessage,
  TranslateMessage, DispatchMessage), `code/client/cl_input.c` (`IN_KeyUp` ignores a key-up "without
  coresponding down").

## Decisions

1. **The shell keeps an Alt shortcut's release only when the program never got the press**
   (`shell.c`, both rules: `&& !d->keys[code]`). `d->keys` already records the presses the focus
   received and is cleared by every focus change (`input.c` `release()`). Alt+Tab with Alt let go
   first still keeps Tab's release from the program that is activated.
2. **The class: a key whose press reached the focused program gets its release, whichever consumer
   sees the release first** (`input.c` `key_settle`, around `desk_input_unfiltered` and
   `desk_input_replay`). After the event has gone through every consumer (shell shortcuts, the
   keyboard Move/Size mode, menus, the power card, display recovery, the logon gate), a release that
   nobody delivered and that the focus is owed is routed to it and counted (`d->gamekeys.owed`).
   Not applied: a release held in the menu type-ahead (it comes back through `desk_input_replay`),
   and the accessibility engine's own stream (StickyKeys latches a modifier on purpose; it re-enters
   through `desk_input_unfiltered`).
3. **Shortcut records are never stale.** A key the program holds is never kept by a stale
   `swallowed()` record, and a new press drops a record whose release was never seen.
4. **DirectInput: no release lost from a full buffer, for every device kind** (`directinput.c`).
   Records are samples (mouse X/Y/wheel, joystick axes and POV hats: superseded by the next sample and
   by GetDeviceState) or transitions (keys, mouse and joystick buttons). A transition displaces the
   oldest sample (a relative delta folds into the next record of the same axis, the sum stays exact);
   when only transitions are left, a release keeps its place as the keyboard already did (pair
   cancel, oldest complete tap, newest press). Before, a mouse buffer full of clicks dropped a
   button's release (Quake III: `+attack` stays on) and joystick buttons had no protection (the
   existing `joystick_test.c` poll with a 3-record buffer lost button 1's press and button 31's
   release; its expectation now keeps the three button records and drops the X and POV samples). This
   deviates from "new data is lost" only for releases, as fx-gamekeys/fx-phantomclick already decided.
   GetDeviceState is exact in every case (it reads the device state, not the buffer); the default
   buffer size stays zero (no buffered data until DIPROP_BUFFERSIZE).
5. **Unchanged, as Windows:** Alt+Space in a WS_SYSMENU window opens its system menu (Wine 10.0
   DefWindowProc WM_SYSCHAR -> SC_KEYMENU ' '); the trial log shows no menu in Quake III.

## Audit of the key path (every stage between the key and Quake III)

| Stage | Can it keep a release from the program? | Now |
| --- | --- | --- |
| Kernel queue, USB/PS/2 (fx-gamekeys) | counted (`[input] lease keys`), RESYNC on loss | unchanged, 0 losses in upd12o |
| Desktop consumers (shell shortcuts, menus, Move/Size, power, recovery, logon gate) | **yes: the stale Alt rule (the cause), and any consumer taking every key** | release owed to the focus is delivered (`owed=`) |
| Desktop transport to the program (fx-gamekeys) | no: edge evicts a character or a RESYNC is owed | unchanged |
| Focus change, lease revoke | `release()` sends every key-up to the old focus | unchanged |
| USER deferred queue (fx-gamekeys) | no: 64-event reserve for edges | unchanged |
| USER key messages (`input.c`) | lParam of the release has the press's scan code and extended bit, so `MapKey` names the same key | checked by the Quake III session test |
| Kernel Win32 message queue | 10 000 messages, FIFO per class | unchanged |
| DirectInput buffers | keyboard: release kept; mouse/joystick: release lost when only clicks filled the buffer | release kept for every kind |

## Host tests

- `tests/host/desktop/v3_test.c` `q3keys_stale_alt` (`test_v3.py`): after an Alt+Tab into a Win32
  window holding the lease, 46 presses, 46 releases and 25 autorepeats of Quake III's keys reach it
  balanced; Alt held for strafe with Alt+F6 used, S and Space still released; Alt+Tab with Alt let go
  first keeps Tab from the new focus; the Start menu over a held W; the display recovery screen takes
  a release the program is owed and `owed` counts it. Fails on the unfixed tree (above); with the
  `key_settle` guard disabled the recovery case fails.
- `tests/host/win32/input/session_test.c` `q3keys_session` (`test_input.py`): Quake III's window
  procedure (`MapKey` model), message loop and `IN_DIMouse` over production USER32 and DirectInput:
  7485 routed events with stalls that overflow the 16-record mouse buffer, 46 presses, 46 releases,
  25 autorepeats, 175 clicks; a buffer full of right-button clicks while Mouse1 is held; no key or
  button left down, GetDeviceState motion exact. With the previous `directinput.c` Mouse1 stays down.
- `tests/host/win32/input/joystick_test.c` (`test_input.py` `test_joystick`): a full buffer keeps the
  poll's three button transitions (release, press, release); GetDeviceState still reads X and the POV.

## T23 records

- `[desktop] lease keys pid=<game> folded=N evicted=N resynced=N released=N owed=N`: `owed` counts
  releases a desktop consumer would have kept from the game. Expected 0 in normal play; any value
  names a consumer to look at, and the key did not stay held.
- `dinput.dll!buffer-overflow-button-release-kept` / `-paired`: a full mouse or joystick buffer kept
  a button's release.
- The owner's check: use Alt+Tab (or Alt+F4 on another program) before starting Quake III, then play
  with W/A/S/D, Space, C, Tab and the arrows; no key may keep acting after it is let go.
