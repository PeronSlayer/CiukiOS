# fx-powerdisp — brightness, display management and battery status (upd10)

Owner request 2026-11-17 20:05: "vorrei un upd10 dove possiamo gestire luminosità e lo schermo in generale, vedere lo stato
della batteria se in carica, scarica ecc." Universal (laptops of 1998–2004 and desktops), first target the trial laptop
(S3 Savage/IX LCD, ACPI firmware). Branch wt/powerdisp from the integration branch wt/beta-img53L.

## Research first (AGENTS.md "Research before implementation", driver rule 2: copy working sequences)
Record sources and versions in `docs/design/power-display.md`:
- ACPI video extension (ACPI spec Appendix B: _DOS, _DOD, _BCL, _BCM, _BQC, _DCS/_DGS/_DSS, notify 0x80/0x81/0x85–0x89) and
  Linux `drivers/acpi/acpi_video.c` (pick a version, list it).
- Laptop vendor fallbacks when _BCM is absent: Linux `drivers/platform/x86/thinkpad_acpi.c` brightness (UCMS/CMOS commands,
  NVRAM level, EC level, hotkey events) and the ACPI EC brightness path; generic: Savage panel backlight/power registers only
  if X.Org savage or the S3 documentation program them (never invent registers).
- The existing ACPICA integration in `src/kernel/acpi/` (sources.c already evaluates _BIF/_BIX/_BST, ec.c, events.c,
  thermal.c), APM in `src/kernel/core/apm*.c`, `power_source.c`, `apps/desktop/power_policy.*`, Control Panel
  `apps/control/power.inc`, Display panel, `src/apps/display.c`. Find out from the trial-machine logs in
  `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/` (latest boot directories, read only, no personal data in the
  report) what the firmware exposes: battery source (ACPI or APM), AC adapter, video device methods, EC, lid.
- Windows 98 behaviour: Power Management applet "Power Meter" tab, "Always show icon on the taskbar", tray battery icon with
  charge level and plug, tooltip "NN% remaining (charging)", low/critical alarms; Display Properties Settings tab
  (resolution, colours, refresh, Advanced: monitor/adapter, LCD/CRT output on laptops).

## Deliverables
1. **Battery status visible at all times**: tray icon in the CiukiOS design language (Ciuki Blue theme, both themes) showing
   charge level, AC plug, charging animation or mark, warning colours at low/critical; tooltip with %, time remaining and
   state (charging / discharging / on AC, fully charged / not installed); click opens a flyout with each battery, state,
   %, time remaining, and links to power options; live updates on ACPI notify 0x80/0x81 on the battery and AC device and
   on APM events, with a slow poll fallback. Works with ACPI batteries and APM-only firmware. Control Panel Power Meter
   consistent with the tray.
2. **Brightness**: a kernel/driver interface (ACPI _BCL/_BCM/_BQC first; vendor fallback as Linux does; none → feature
   absent, not faked) with a user API, a slider in the tray flyout and in Display/Power settings, Fn hotkey events reflected
   in an on-screen indicator (OSD) when the firmware reports them, level persisted per power source (AC / battery) and
   restored at boot and resume. Permissions: any user may change brightness.
3. **Display management in general**: Display Properties covers resolution, colour depth and refresh with the
   Windows-style 15-second "keep these settings?" confirmation and revert; on laptops output selection (LCD / external
   monitor / both) through ACPI _DSS or the driver's own documented method if available, panel expansion/centering if the
   upstream Savage DDX supports it; screen-off timeout (DPMS, already in power schemes?) checked end to end. Reuse the
   existing lease and modeset paths; no regressions for full-screen games (Q3, Duke, Half-Life).
4. UI: English and Italian strings, Windows units, Windows 98 behaviour with CiukiOS visuals; no clipped or crowded layouts
   (check with the layout checker and look at rendered frames at 800x600 and 1024x768, both themes).

## Tests and limits
Host tests for the ACPI method parsing (_BCL list orders, _BST states, unknown values), the policy (per-source levels,
restore), the tray rendering (frames, both themes, EN/IT) and the display confirm/revert flow; extend the ACPI host fixtures
with a DSDT shaped like the trial machine's when the logs show it. Host suites green (kernel core, ACPI, desktop UI plain +
sanitizers, control panel), SDK build check with /home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/tools/ciuki-sdk.
No QEMU, no image builds, no git commits, nothing from legacy/local copied into tracked files.
List for the lead the serial/disk log records to look for on the trial machine (battery source, brightness method found,
level changes, hotkey events).
Report: build/codex/fx-powerdisp-report.md.
