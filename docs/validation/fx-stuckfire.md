# fx-stuckfire: a held fire button or key stays pressed in DOS games

Directive: `docs/directives/fx-stuckfire.md`. Owner report 2026-11-30, trial
machine on upd12y (boot 96): Duke Nukem 3D sometimes keeps firing after the
left mouse button (and possibly a key) is released.

## Trial evidence (boot 96, vm=1 generation 44335)

- The session ran in a hardware full screen (`fullscreen=1 ... mode=3`, then
  the game's own VBE mode set `4F02h BX=4103h`, 800x600x256 with the linear
  frame buffer), through the firmware VBE path: `vm_perf_vga` windows with
  `flips=229` and `flips=217` per 5 s are the per-frame display-start calls
  of the VBE 2.0 protected-mode interface.
- The game polls the mouse (`vm_perf_mouse in=2910 polls=5910 out=0
  merged=0`: no INT 33h event callback, only polling).
- The return to the window took `restore_ms=722` (`[dosvm] fullscreen_return
  ... restore_ms=722`).
- The log had no per-release record; the lost or late release itself was not
  visible. This change adds that record (below).

## Sources

- Windows 95 DDK, `VKD_Reflect_Hot_Key`
  (<https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2971.HTM>; same text in
  the Windows 3.1 DDK, <https://dos-help.soulsphere.org/vdag31qh.hlp/VKD_Reflect_Hot_Key.html>):
  "VKD simulates the required key strokes to get the virtual machine into the
  specified shift state, then it simulates the key strokes for the hot key
  itself, and finally simulates key strokes to get the virtual machine to
  match the current global shift state." `VKD_Force_Keys` (S2968.HTM): scan
  codes are "processed in the context of the focus virtual machine". The VM's
  key state is kept consistent with the physical one by synthesized key
  strokes. No public text describes VKD's handling of held keys at a focus
  change; CiukiOS keeps its existing rule (a focus or full-screen change
  releases every key and button the VM holds) and now counts it.
- Windows 95 DDK, VMOUSE: `VMD_Post_Pointer_Message` (S2A4F.HTM) carries the
  button *state* ("A flag is set if the corresponding button is down"); a
  non-system VM with the mouse focus gets the data through its INT 33h
  function 0Ch callback (S2A69.HTM); `VMD_Get_Mouse_Owner` (S2A59.HTM),
  `VMDAPI_SET_MOUSE_FOCUS` (S2A62.HTM). No public text on button state at an
  owner change.
- Windows 98 Resource Kit (local, read-only `build/rskt/` in the lead
  checkout), chapter 28 `wrkc28_3.htm` and chapter 30 `wrkc30_3.htm`:
  Kbdhid.vxd maps USB keyboard reports into the legacy scan-code format of
  Vkd.vxd, Mouhid.vxd maps USB mouse reports into the legacy format of
  Vmd.vxd. USB and PS/2 input share one virtualisation path, as CiukiOS's
  merged input queue does. This is the Windows 9x VxD architecture, not NT's
  NTVDM.
- Microsoft Mouse Programmer's Reference, 2nd ed. 1991
  (<https://ftp.mirrorservice.org/sites/www.bitsavers.org/pdf/microsoft/mouse/Microsoft_-_Microsoft_Mouse_Programmers_Reference_2nd_1991.pdf>):
  function 5 and 6 counts are set to 0 after the call (p. 133); function 11
  mickeys are set to 0 after the call (p. 147); function 12 is called with
  "AX Condition mask ... BX Button state" (p. 150); functions 22/23 save and
  restore the driver state to interrupt a program that uses the mouse
  (pp. 169-170). Ralf Brown's Interrupt List: INT 33h 0003h
  (<https://www.ctyme.com/intr/rb-5959.htm>, "BX = button status"), 0005h
  (rb-5961), 0006h (rb-5962), 000Bh (rb-5967), 000Ch (rb-5968), 0016h
  (rb-5979), 0017h (rb-5980).
- OS/2 Museum, "IBM PC/AT 8042 Keyboard Controller Commands"
  (<https://www.os2museum.com/wp/ibm-pcat-8042-keyboard-controller-commands/>):
  disabling the keyboard interface (command byte bit 4, ADh/AEh) "is
  typically used by keyboard interrupt service routines ... Because the
  keyboard itself is scanning, keystrokes will not be lost unless the
  keyboard interface is disabled for extended periods of time." IBM AT 5170
  Technical Reference, section 4, pp. 4-3 and 4-13: the keyboard has a
  16-character FIFO buffer; "If the clock line is low (inhibit status), data
  is stored in the keyboard buffer."
- Duke Nukem 3D 1.5 GPL source (<https://github.com/videogamepreservation/dukenukem3d>):
  `source/PLAYER.C` `getinput()` calls `CONTROL_GetInput(&info)` and sets
  `loc.bits |= BUTTON(gamefunc_Fire)<<2`; `getinput` runs from
  `faketimerhandler()` in `source/GAME.C` once per game tick. `_FUNCTIO.H`
  defaults: Fire = LCtrl/RCtrl, `mousedefaults[] = { "Fire", "Strafe",
  "Move_Forward" }` (left button fires). `KEYBOARD.H`: `KB_KeyDown[]`, the
  key-state array set by the keyboard ISR through `KB_KeyEvent`. The input
  library is the binary `MACT386.LIB`; per its disassembly (research agent's
  reading of the binary, not documentation) `MOUSE_GetButtons` is INT 33h
  AX=3, `MOUSE_GetDelta` AX=0Bh, and the INT 9 handler reads port 60h once,
  pulses port 61h bit 7 and sends EOI. Ken Silverman's Build `SRC/GAME.C`
  `keyhandler()` reads port 60h once per IRQ 1 and clears `keystatus[]` on a
  break. A Build game therefore reads the button state (AX=3) once per tick:
  a press and release between two polls is invisible on any DOS mouse
  driver, and a release that never reaches the INT 33h state leaves the
  game firing.

## Audit: every path a release can take

| Layer | Path | Before | After |
| --- | --- | --- | --- |
| PS/2 device | packet decode, lost packet boundary, overrun | release or RESYNC (fx-rclick, fx-gamekeys) | unchanged; host test `i8042_test stuckfire` |
| USB HID | report to `input_usb_event`, refcounts with PS/2, detach | balanced; detach releases every reported key and button (`usb_hid_release`) | unchanged; host test |
| Merged queue | overflow `queue_resync`, secure domain switch | hook gets RESYNC before the queue does | unchanged; host test (overflow while held) |
| Full-screen hook | button edge during a display hold (every firmware VBE call, including the per-frame 4F07h), mode set, or pending return | **dropped**: INT 33h kept the button down until the next click | applied; motion and wheel too (pure INT 33h state) |
| Full-screen hook | Ctrl/Alt edges given to the desktop as well, forwarded back by the focused DOS Box | **applied twice**: a late desktop copy pressed Ctrl (Fire) again after the real release | desktop copies ignored while the hook owns the VM (`relay_ignored`); the DOS Box's own keys (paste, autorun) still apply |
| Full-screen return | hook still owns the VM during the adapter restore (722 ms on the trial); its keys/buttons released *before* it | a press during the restore stayed held until the desktop's RESYNC (its release went to the desktop, which never saw the press) | released in one IRQ-exclusive step with the owner clear; same in the entry rollback |
| Desktop | Start menu / shell consumed a release whose press the DOS window took | **lost** | a DOS window that received a press receives its release first |
| Desktop | exclusive-mouse capture ended (menu, switcher) with a button held | press not in `routed_buttons`: release and focus change did not reach the window | routed and released by `release()` at a focus change |
| Desktop transport | slow client, full transmit ring | edge-preserving eviction, `resync_pending` (fx-phantomclick, fx-gamekeys) | unchanged |
| DOS Box | release with the pointer over the toolbar | **kept as a toolbar click** | a release of a button whose press reached the VM goes to the VM |
| DOS Box | properties, font menu, Mark (toolbar) | RESYNC first | unchanged |
| Kernel window path | button release while the VM's capture had ended | **dropped** (`!mouse_captured`) | a release always reaches a held button |
| Kernel | focus change, RESYNC, Mark (keys) | release keys and buttons | unchanged; counted per cause |
| Virtual 8042 | event while the guest disabled the keyboard interface (ADh / command byte bit 4) | **dropped, `held` updated**: the break never reached the game | kept in order and sent on AEh / bit 4 clear (the keyboard's own buffer) |
| Virtual 8042 | full byte FIFO | release reserve (fx-dukekeys) | unchanged; counted (`dropped`) |
| INT 33h | 03h status, 05h/06h counters, 0Bh motion, 0Ch callback | immediate state; counters latch every edge | unchanged; a release before any read of its press counted as `merged` |
| INT 33h | 17h restore of a state saved while a button was down | **re-pressed the button** for every later 03h read (the host reports transitions only, never a full packet that would correct it) | the live button state is kept (`restore_kept`) |

## Netlog record

Four lines per VM with any input, once, when the VM is destroyed
(`dosvm_destroy`; held counts are taken at `dosvm_stop`, before any release):

```
[dosvm] input-audit vm=V gen=G part=mouse press=L/R/M release=L/R/M forced=L/R/M merged=L/R/M refused=L/R/M held_end=N restore_kept=N
[dosvm] input-audit vm=V gen=G part=keys make=mod/ext/std break=mod/ext/std repeat=mod/ext/std
[dosvm] input-audit vm=V gen=G part=keyloss forced=mod/ext/std dropped=mod/ext/std make_dropped=N deferred=N relay_ignored=N held_end=N queued_end=N
[dosvm] input-audit vm=V gen=G part=release focus=runs/keys/buttons fullscreen=runs/keys/buttons resync=runs/keys/buttons
```

Buttons: left, right, middle. Key classes: `mod` Ctrl/Alt/Shift/Windows
(Duke Nukem 3D's Fire and Strafe), `ext` other E0 keys and Pause, `std`
ordinary keys. `forced`: releases a focus, full-screen or RESYNC release
synthesized. `merged`: a release applied before any guest read (03h, 05h/06h,
a callback) saw its press. `refused`: a release refused while the VM held
the button (0 by design). `dropped`: breaks refused by a full keyboard (0 by
design). `deferred`: events kept while the guest inhibited the keyboard.
`relay_ignored`: desktop copies of full-screen input not applied twice.
`release`: how many releases ran per cause and how many keys and buttons
were still held then. `held_end`/`queued_end`: held at the stop, and bytes
the guest had not read. A healthy session shows `held_end=0` after a normal
exit, `refused=0/0/0` and `dropped=0/0/0`.

## Host tests

- `scripts/test/host_kernel_tests.sh --dosvm-stuckfire` (also part of the
  default DOS VM run and of `CIUKI_VM_KEYBOARD`): `tests/host/dosvm_stuckfire_test.inc`.
  Production hook, window transport, virtual 8042, PIC/IRQ routes and
  INT 33h: releases inside a firmware VBE pin, a mode hold and a pending
  return for each button; sub-poll taps from PS/2 and USB sources; a held
  button across focus loss and return; an uncaptured release; desktop copies
  of Ctrl/Alt arriving after the hook's edges, a held-back Alt, a lost
  release copy, a late RESYNC copy, paste still typed; releases typed while
  the guest inhibited the 8042 interface (ADh and command byte), with a focus
  loss in between; make/break pairs shorter than one IRQ 1 handler pass
  under six IRQ routes; a press, Ctrl and W during the adapter restore of a
  real `dosvm_fullscreen_leave`; INT 33h 16h/17h in 16- and 32-bit
  protected mode; the session record.
- `i8042_test stuckfire` (`tests/host/i8042_stuckfire_test.inc`): PS/2
  packets, sub-poll taps, a lost packet boundary, USB HID, a USB/PS/2 overlap
  of the same button and a queue overflow reach the full-screen hook
  balanced.
- `DESKTOP_TEST_ONLY=stuckfire` desktop host model (`test_stuckfire_dos_release`):
  a DOS window's release after the exclusive capture ended, away from the
  window, and at a focus change, never doubled.
- DOS Box main loop, `tests/host/desktop/dosbox_loading_test.c` scenario 70
  (`test_desktop.py` `test_dosbox_stuckfire_toolbar`): a press in the
  program's area, the pointer moved over the toolbar, the release reaches
  the VM (`CIUKI_DOSVM_INPUT`) instead of being taken as a toolbar click.

## Decisions

- Releases at focus, full-screen and RESYNC boundaries stay releases (no
  re-press of keys still physically held when the VM regains the input).
  VKD's documented hot-key behaviour re-synchronises the VM to the global
  shift state; CiukiOS's existing choice is the conservative one for games
  (a held Fire key does not resume firing after Alt+Tab). Not changed here.
- An inhibited interface defers, a disabled scanner (F5h) drops, as on the
  device.
