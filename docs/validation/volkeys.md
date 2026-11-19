# volkeys: hardware volume keys on the trial laptop (build 5aa45cc4)

Written 2026-11-19. Host evidence only; the hardware check belongs to the lead.

## Evidence (private serial log of build 5aa45cc4, read in place)

- Boot: `[ec] thinkpad volume=0`, `poll_ms=2000`, `keys watch_ms=100 source=nvram`,
  `volume=3` (first sync of the default 20 % master: level (20*14+50)/100 = 3),
  then `volume=0` right after the logon (the user's saved preference, 0).
- Then no `[ec] thinkpad volume=` record, no `Volume` toast and no
  `[ec] thinkpad io=` / `[kernel] smi count` window in about 90 minutes
  (build upd11 `q3-upd11-1146`: five `io=9 transactions=1` windows, two
  `Volume` toasts, level changes 3 and 4 at the key presses).
- The AC'97 codec holds master 0 (`reg02=9f1f`, `reg18=8808`: both muted) for the
  whole session: a system master of 0 mutes master and PCM
  (`ac97.c master_until`), which is correct for a volume of 0.
- Kernel EC/audio/desktop code between upd11 (30a4b321a106) and 5aa45cc4
  (edcd37dd9) is unchanged for thinkpad_ec.c, audio/*, ac97.c, the volume
  toast path (only the speaker icon name changed, fx-deskurgent).

## Decision

The static chain EC register 30h -> `thinkpad_ec_volume_poll` -> `ec_master`
(5 points per level) -> `master_refresh` -> `audio_backend_master` ->
`master_changed` -> desktop `mixer_read` -> toast/tray is intact and covered by
`tests/host/audio/thinkpad_ec_test.inc`. The log does not show a register
change after the logon, so the break is either (a) the firmware not updating
register 30h on the key presses (no host-visible cause found; the SMI/legacy
USB state differs from upd11: `legkey=0700` instead of `2700`, UHCI legacy
re-arm clearing from fx-rclick) or (b) the worker not reading. The new poll
record tells which on the next trial.

Fixed class (defensible from the code, host-proved): a poll that follows a
failed EC transaction (`available=false`) went through `ec_set`, which rewrote
register 30h from the shared master. Presses applied by the firmware meanwhile
were reverted and never logged. Recovery now reads first and adopts a moved
register (steps mirrored into the master, level sync re-armed, active cadence).

Diagnostics added: `[ec] thinkpad poll mirrors=N changes=N errors=N active=
available= status=XX nvram=XX master=L/R mute= sync=` every window while the
monitor runs, so a log proves the worker reads the register and shows the raw
values.

Sources: Linux v6.12 drivers/platform/x86/thinkpad_acpi.c (volume subdriver:
EC 0x30 level bits 0-3 max 14, mute bit 6; NVRAM 0x60 hotkey polling),
docs f2-96, f1-100, f4-18.
