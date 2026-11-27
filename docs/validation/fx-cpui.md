# Control Panel layout audit

The fx-cpui directive requires a common client coordinate system, readable
Display Settings, and English/Italian model bounds checks. Host renders are
review evidence only; the lead owns image and hardware validation.

## Sources and implementation decisions

- Microsoft's [Windows Interface Guidelines, February 1995](https://ics.uci.edu/~kobsa/courses/ICS104/course-notes/Microsoft_WindowsGuidelines.pdf),
  chapter 13, Grouping and Spacing / Alignment / Button Placement, recommends
  consistent seven dialog base unit margins, aligned label baselines and
  grouped commands. The preliminary edition says at least three units between
  controls; fx-cpui specifies four, which is the project's spacing requirement.
- Microsoft's [Win32 layout specifications](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/bb226818(v=vs.85))
  specify 50 by 14 DLU command buttons and room for translated labels.
- [MapDialogRect](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-mapdialogrect)
  defines horizontal conversion using the font's average width divided by four
  and vertical conversion using its height divided by eight. Pixels and DLUs
  must not be treated as interchangeable.
- The local Windows 98 Resource Kit, chapter 24, `wrkc24_3.htm`,
  "Configuring the Display", describes adapter/driver, resolution, colour depth,
  appearance and monitor configuration within Display Properties. No private
  Resource Kit material is copied into the repository.

The browser rebuild in `apps/control/app.c` incorrectly applied RIGHT/BOTTOM
translation to widgets anchored to both opposing edges, then grew those same
widgets. It also tested a composite GROW mask for any matching bit. Rebuilds
must use the same mutually exclusive move-or-grow semantics as `du_resize`.
This preserves the initial client origin and the full-width bottom status bar
at saved, resized, maximized and restored geometries.

The folder's applet and category labels belong to the desktop translation
domain. Its shared catalog marker used a doubled ampersand while the applet
table used a single ampersand; use the table's literal key in both places.
Display Settings must expose
the already available driver, acceleration and monitor status on its main page.

Detailed defects, commands, results and before/after index are recorded in
`build/codex/fx-cpui-report.md`.

## Host evidence and limits

`nice -n 19 python3 -B tests/host/desktop/test_control_ui.py` checks 2,028
1024x768 host frames across English/Italian and Ciuki Blue/Windows Standard.
The reviewed baseline emitted 1,240 diagnostics; the fixed model emits none
and matches the reviewed pins. Browser geometry checks cover six sizes,
including 738x540, with category rebuild, applet return, maximize and restore.
The new absolute model checks complement the existing localization comparison
and pixel hashes; they fail even when both languages share the same defect.

This matrix renders native libdeskui pages, dialogs and Printers. The external
Win32 Modems/Telephony dialogs in `sdk/win32/tapi32/ui.c` still need a production
Win32 rendering harness. The model checks establish bounds, overlap and text
fit, not universal numerical DLU compliance or exhaustive focus-state coverage.
Those remaining checks must precede full acceptance of the directive.

The existing ABI and Control Panel completion commands reached their functional
PASS output but failed at LeakSanitizer shutdown under sandbox ptrace. They
must be rerun with leak checking intact in a supported host environment; they
are not green evidence here. No OS image or hardware validation was performed.
