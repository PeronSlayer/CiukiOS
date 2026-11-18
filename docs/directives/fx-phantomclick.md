# fx-phantomclick — phantom mouse clicks with the USB mouse in full-screen Quake III (owner 2026-11-18 22:40)

- **Origin:** owner report on upd12a (identity 6bb6c059): Quake III runs better, but with the USB mouse there are
  occasional phantom clicks; seen only in Quake III (not noticed on the desktop); the TrackPoint was not reported.
- **Implementer:** Claude Sonnet, effort high, second account. Host tests only; the lead fetches the T23 logs and runs QEMU.

## Paths to audit (whole class, not one instance)

1. **Direct input route (fx-dinputdirect):** `src/kernel/proc/lease_input.c`, `drivers/i8042.c` `enqueue`,
   `apps/desktop/input.c` `desk_lease_route_tick`, `sdk/win32/user32/desktop.c` `lease_input_drain`, DirectInput
   (`dinput` mouse device data/state). Look for: a button press delivered twice (route and desktop path both active
   at a transition), button state handed back at disarm/re-arm and replayed as a new transition, a release dropped by
   the 1024-record overflow or by the disarm "records not read are dropped" rule (a press without its release, then a
   synthesized press), DirectInput GetDeviceState vs GetDeviceData disagreeing about held buttons, left-handed swap
   applied twice.
2. **USB HID (fx-usbhid, fx-rclick):** the 250 ms UHCI LEGSUP re-check and the re-check after every APM call. If it
   resets or re-enumerates the controller/port, the first report after it is compared with a zeroed previous state:
   any held button becomes a fresh press, a release can be lost. Also boot-protocol vs report-protocol switches,
   report-ID handling, short/NAK'd interrupt transfers parsed as reports with button bits, and toggles (DATA0/1)
   re-delivering the same report as a new one.
3. **Merging USB and PS/2 into one native queue:** two devices' button states merged by OR or by last-writer; a USB
   release while the TrackPoint reports "no change" must not generate a press.

Follow Linux 6.12 `drivers/hid/usbhid/hid-core.c`, `hid-input.c` (state is per report; a lost report never invents
a press) and `drivers/usb/host/uhci-*` for the LEGSUP/reset handling; cite file and version.

## Required

- Root cause with evidence (host reproduction; the lead adds the T23 log records when available in
  `legacy/local/physical/`, read in place, never copied into tracked files).
- Fix of every path above that can invent or lose a button transition; regression tests that fail on the old code
  (route arm/disarm with a held button, overflow with a pending release, LEGSUP re-check during a held button,
  duplicate report, USB+PS/2 merge).
- `docs/validation/fx-phantomclick.md`; report `build/codex/fx-phantomclick-report.md` with the T23 records to check.

Suites: kernel host tests touching input/lease (`scripts/test/host_kernel_tests.sh` input/USB groups),
`tests/host/test_lease_input.py`, `tests/host/desktop` input tests, win32 user32/dinput tests.
