# fx-powerdisp validation: battery status, brightness, display management

Directive `docs/directives/fx-powerdisp.md`; design and sources
`docs/design/power-display.md`. Host evidence only; QEMU and hardware
evidence belong to the lead.

## Root causes found

1. **No battery data on the trial laptop since fx-18.** The APM BIOS's
   Connect (5301h) writes back SMI_EN's low byte (port 1030h, value 23h);
   the fx-18 window kept the chipset PMBASE block read only, the call
   faulted, the BIOS VM was quarantined and APM never connected. ACPI is
   firmware-owned there, so no provider reported AC or battery: the tray
   meter (shown only with a battery) never appeared and the Power Meter was
   empty. The host fixture's Connect did not touch the port, so the rule was
   never exercised. Fix: bounded SMI_EN write-back
   (`apm_port_window_smi_en`).
2. **No brightness interface existed** (no ACPI video support, no vendor
   method, no user API). Added the call-73 BRIGHTNESS record with an ACPI
   video method (Linux acpi_video.c sequence) and the read-only IBM ThinkPad
   NVRAM level (thinkpad_acpi.c), first registration wins.

## Decisions

- SMI_EN rule: set no enable that was not already set (after the f1-94
  mitigation), never BIOS_RLS, never clear GBL_SMI_EN/APMC_EN; rest of the
  PMBASE block read only. Windows 98 runs the APM BIOS with full I/O access;
  this is the bounded equivalent.
- The ACPI inventory's 64-record cap is not raised in this lane (would start
  ACPI battery/thermal AML through the EC under firmware ownership on the
  trial laptop); recorded for a lead decision.
- Trial laptop brightness is read only (Fn keys change it in firmware):
  Linux v6.12 does not set IBM brightness without ACPI video or `\UCMS`
  AML, and no AML runs on a firmware-owned machine; no EC register write is
  invented. The level and Fn-key changes reach the UI (OSD, slider).
- Output selection is left to the firmware hotkey; the Savage upstream
  method (S3 BIOS 4F14h via the DDX `CrtOnly` option) is not exposed yet;
  panel centering is unsupported upstream.

## Host tests

| Test | Covers | Fails on the old code |
| --- | --- | --- |
| `tests/host/apm_t23_test.c` (kernel suite) | the T23-shaped BIOS's Connect writes SMI_EN 23h; window verdicts for set/clear/BIOS_RLS/other PMBASE registers; `smi_en=` record | yes: with the old port policy the connection, battery and AC checks fail (8 failures) |
| `tests/host/backlight_test.c` (kernel suite) | `_BCL` parse (ascending, reversed, no AC/battery pair, one missing, duplicates, invalid element, too short, over 32), next level for 0x85-0x89 and off-list values, `_BQC` index and reversed index, percent, ThinkPad NVRAM decode, the service (register/busy/refusal, initial vs firmware changes, SET queue/PENDING/ERANGE/ENOTSUP/error, nearest for bad values, unregister) | new interface |
| `tests/host/acpi/events_test.c` scenarios `video`, `video-index`, `video-none` (ACPI suite, production ACPICA) | `_DOS(0)`, `_BCL` levels, `_BQC` quirk test and index detection, level restored, SET through the worker, Notify 0x86/0x87 stepping, `_BCL` without `_BCM` ignored, withdrawal with ownership | new interface |
| `tests/host/acpi/compile_target.py` | i686 canonical flags for `acpi/video.c`, `core/backlight*.c`, `core/apm_ports.c`, `core/apm_platform.c`, `drivers/thinkpad_ec.c` | n/a |
| `tests/host/abi_layout_test.c` | `struct ciuki_backlight` layout and constants | n/a |
| `tests/host/desktop/test_desktop.py` `test_powerdisp_shell` | tray gauge, flyout, brightness slider, OSD, per-source brightness, power status, G11/G11B, DPMS from the scheme timer; frames in both themes, 800x600 and 1024x768, EN and IT | new behaviour |
| `tests/host/desktop/power_policy_test.c` | per-source brightness parse/format, nearest-index mapping (2..32 levels), apply at first record / source change / resume, Fn-key storing, read-only and unknown cases | new behaviour |
| `tests/host/desktop/control_test.c` (`test_control_display_positions`) | Power Schemes brightness row absent / read-only / per-source sliders, Display Settings Brightness... button, 15-second Display confirm/revert unchanged | new behaviour |
| `tests/host/desktop/test_control_ui.py` + `control-ui-goldens.json` | layout audit of every Control Panel page (2256 frames, 0 findings), 12 new frames, 4 Power Meter frames re-pinned | n/a |
| `tests/host/test_render3d.py` `test_target_objects` | now skips `src/kernel/acpi/*.c` (they need the ACPICA recipe flags; `compile_target.py` covers them) | the old harness failed on any lane that edits an ACPI file |

Results are listed in `build/codex/fx-powerdisp-report.md`.

## Display management, checked

- Display Properties' Windows 98 15-second confirmation and revert
  (`apps/control/display.c`, `CONFIRM_TIME`) is unchanged and covered by
  `test_control_display_positions`.
- Turn off monitor: the scheme's timer never reached DPMS (it read G10's
  `monitor_seconds`, which no page writes). DPMS now uses the active scheme's
  value for the current source once a power record exists (power-policy.md
  item 6); DPMS stays suppressed during leases, full-screen windows and the
  logon gate.
- Output selection and panel centering: not implemented (see the design
  record); the firmware hotkeys keep working.
