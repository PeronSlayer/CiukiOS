# fx-keyhold: a key press lasts at least one game frame

Follow-up to fx-dosvm-beta1 item 3 (`docs/validation/fx-dosvm-beta1.md`),
2026-10-31. Host evidence only; the lead reruns the titles on QEMU. Report:
`build/codex/fx-keyhold-report.md`.

## Evidence

Calibration on f3fbac42 (`CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/`):

- Raptor be88e53e, "Abort Mission?": Y held 0.2 s on the host is ignored.
  The `[dosvm] kbd` record shows make 15h and break 95h queued and both read
  from port 60h in one record interval (`events=2 queued=2 in60=2 data=95
  drops=0`); Raptor's handler reads 60h twice per byte, `int9=0`.
- Run 99eccce2: the same Y, with make and break in separate records, works.

Nothing is lost: when the VM does not run during the hold (descheduled, or
IRQ 1 deferred), make and break reach the guest back to back and the key is
down for microseconds. Games that sample their INT 9 key table once per
frame (Raptor, Cosmo's in-game Q, Wolfenstein-style menus) never see it.

## Sources

- BB-MAS keystroke dataset (Belman et al., [arXiv 1912.02736](https://arxiv.org/pdf/1912.02736)):
  average key-hold durations of about 102-168 ms on a desktop keyboard,
  71-103 ms on tablet and phone.
- PS/2 keyboard command F3h, typematic rate/delay ([HelpPC keyboard commands](https://people.cs.nycu.edu.tw/~lwhsu/course/os/helppc/keyboard_commands.html),
  [HelpPC INT 16h AH=03h](https://people.cs.nycu.edu.tw/~lwhsu/course/os/helppc/int_16-3.html)):
  repeat delay 250, 500, 750 or 1000 ms (default 500 ms).
- Frame periods: the BIOS timer tick is 1,193,182 / 65,536 Hz = 18.2 Hz
  (54.9 ms); VGA mode 13h refreshes at 70 Hz (14.3 ms); 35 Hz game loops
  run at 28.6 ms.

## Decision

A break whose make guest code read from port 60h less than 60 ms of guest
time ago (the VM's PIT timeline, which advances only while the VM runs)
waits in the keyboard: no OBF, no IRQ 1, port 60h keeps returning its last
byte. `dosvm_kbd_clock`, called whenever the PIT timeline advances, releases
it.

- 60 ms covers one frame of a loop paced by the 18.2 Hz BIOS tick and
  therefore of every faster loop. It is below the shortest typical human
  hold, so an ordinary press is never lengthened, and far below the 250 ms
  minimum typematic delay, so a paced key never looks auto-repeated.
- Only the break is held, as a whole sequence (E0 B7 E0 AA for Print Screen,
  E0 C8 for Up). Makes, typematic repeats, Pause and command replies are
  never held, and a break that arrives after the hold elapsed loads at once.
- Bytes keep their order: the held break stays at the head, and later keys
  wait behind it by at most the hold.
- A focus or full-screen change (`dosvm_kbd_release`), a keyboard reset
  (F5h/FFh) or a command reply queued by the guest ends the hold. Bytes then
  load in order, and no break queued before the change is paced.
- A make that only the ROM INT 9 translated is not paced. The key is then a
  character in the BIOS buffer and nothing in the guest tracks its press,
  so DOS typing keeps its speed. The BIOS shift flags at 0417h are therefore
  not paced either.
- Up to 8 keys are tracked at once (`DOSVM_KBD_DOWN`); a ninth simultaneous
  key is delivered unpaced. `[dosvm] kbd` gains `paced=`, the number of
  breaks held in the record window.

Host model (`tests/host/dosvm_keyhold_test.inc`): make and break queued back
to back while the VM was off CPU. The guest's IRQ 1 handler reads port 60h
twice, as Raptor does, and keeps a key table; the game loop samples it every
16.7 ms of guest time, in all six IRQ routes. Before: Y down in 0 of 3
frames. After: 3 of 3, and the following S in 4 frames.
