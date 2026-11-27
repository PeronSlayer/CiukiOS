# Control Panel preference transactions

Scope: `docs/directives/fx-cpfunc.md`; behaviour and English wording in
`apps/control`. The separate visual lane owns toolkit styling and spacing.

Primary sources consulted before implementation:

- Microsoft, [About Property Sheets](https://learn.microsoft.com/en-us/windows/win32/controls/property-sheets):
  property pages report edits; Apply commits them without closing the sheet.
- Microsoft, [PSN_APPLY](https://learn.microsoft.com/en-us/windows/win32/controls/psn-apply):
  validate before committing; a failed validation or write must keep the sheet open.
- Microsoft, [PSN_RESET](https://learn.microsoft.com/en-us/windows/win32/controls/psn-reset):
  Cancel discards changes since the last successful Apply.
- Microsoft, [WM_SETTINGCHANGE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-settingchange):
  consumers reload the affected settings after a successful change.
- Owner-provided Windows 98 Resource Kit, chapter 7, `wrkc07_2.htm` and
  `wrkc07_3.htm`, in `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read only):
  profile preferences belong to the user's profile; computer policies have a
  separate scope. Chapter 23, `wrkc23_2.htm`, table 23.1 describes the applets.
  This material is research input and is not copied into the repository.

Repository comparison: Display, Regional Settings, Date/Time and Internet
already have explicit Apply paths. Mouse, Keyboard, Sounds, Power,
Accessibility, Taskbar and Notifications save ordinary preference edits from
their individual event handlers. Closing those pages cannot undo these writes.
The desktop settings writer already reports durable completion, and the
existing `DESK_SETTINGS_RELOAD` request is deferred until that completion.

Implementation decision: stage ordinary preference edits in the applet; use
the existing writer and reload request on Apply/OK. Keep a baseline for the
last successful Apply, merge only edited fields into the current file, retain
edits on failure and prevent navigation while a write is pending. Explicit
operations such as installing a font, deleting an account, clearing history,
testing hardware or removing a program remain individually confirmed actions;
Cancel cannot reverse a completed operation of that kind. Do not change
account privileges, settings paths, the public ABI or hardware capabilities.

Verification and the applet/control audit are recorded in
`build/codex/fx-cpfunc-report.md`. Host evidence does not qualify a hardware
image or prove cross-process delivery on the running OS.

## Settings drawn as controls (state never in a push-button caption)

Sources:

- Microsoft, [Check Boxes (Design basics)](https://learn.microsoft.com/en-us/windows/win32/uxguide/ctrl-check-boxes):
  an independent on/off choice is a check box whose label names the setting.
- Microsoft, [Drop-Down Lists](https://learn.microsoft.com/en-us/windows/win32/uxguide/ctrl-drop-down-lists):
  one choice out of a fixed set of named values.
- Microsoft, [Command Buttons](https://learn.microsoft.com/en-us/windows/win32/uxguide/ctrl-command-buttons):
  a push button starts an action; its caption does not report a state.
- CiukiOS design language (lane fx-w98ui, `docs/design/ciukios-design-language.md`
  on branch `wt/fx-w98ui`), principle 4 and the inconsistency table: on/off is a
  check box, one-of-several a radio group or drop-down list, an action a push
  button; labels say values in words, not encodings.
- Reference implementation withdrawn from fx-w98ui
  (`build/codex/fx-w98ui/withdrawn-control-wording.patch` in the main tree),
  applied here by hand for its control model and wording only; its layout hunks
  (Control Panel home header, page panel, Network tabs, Regional command order,
  Appearance colour column, Sounds list heights) stay with fx-w98ui.

Decisions (whole defect class, every Control Panel push button whose caption
carried a state, found by grepping `DU_BUTTON` with formatted captions):

| Applet | Was | Now |
| --- | --- | --- |
| Display > Background | button "Desktop icons: On" | check box "Show icons on the desktop" |
| Display > Effects | four buttons "[X] Use large icons" ... | group "Visual effects" with four check boxes |
| Display > Effects | buttons "Documents icon: Home", "Recycle Bin icon: Trash" | group "Desktop icons" with two drop-down lists (Home/Folder, Wastebasket/Delete sign) |
| Display > Appearance | buttons "Bold: On", "Italic: On" | check boxes Bold, Italic |
| Display > Appearance | button "Font: <name>" cycling on each click | label "Font:" and a drop-down list of the UI fonts |
| Sounds | button "Mute: Off" | check box "Mute all" |
| Date/Time | buttons "24-hour clock: On", "Show seconds: Off" | check boxes |
| Mouse | button "Pointers: <scheme>" | action button "Pointers..." with a "Scheme: <name>" label beside it |
| Regional Settings | edit field "Measurement (0=metric, 1=US)" | drop-down list "Measurement system:" Metric / U.S. |
| Regional Settings > Number, Currency | edit fields "Negative order (0-4)", "Positive order (0-3)", "Negative order (0-15)" with encoding tables below | drop-down lists "Negative number format:" and "Position of currency symbol:" showing each order as an example drawn with the current symbols; orders from Microsoft [LOCALE_INEGNUMBER](https://learn.microsoft.com/en-us/windows/win32/intl/locale-inegnumber), [LOCALE_ICURRENCY](https://learn.microsoft.com/en-us/windows/win32/intl/locale-icurrency), [LOCALE_INEGCURR](https://learn.microsoft.com/en-us/windows/win32/intl/locale-inegcurr) |
| Network > Adapter | button "Media: 10 Mb/s, half duplex" cycling, "full"/"half" untranslated | label "Media type:" and a five-entry drop-down list; Status tab duplex words marked for translation |
| Game Controllers > Game properties | buttons "Game: <title>", "LPT1: <mode>" cycling | labels with drop-down lists of the games and of the four LPT1 modes |

Every converted control keeps the staged Apply/Cancel behaviour of its page: a
check box posts `DU_EV_CHANGE` with its new value, a drop-down list posts
`DU_EV_SELECT`; the handlers set the field from the value instead of toggling,
so a repeated event cannot invert the setting. Italian strings use the
Windows 98 Italian terms (Grassetto, Corsivo, Effetti visivi, Cestino,
Sistema di misura).

Not converted (recorded in the report): Game Controllers > Game properties
still cycles Joystick, COM1-COM4 and the LPT port through push buttons whose
captions show the value. The joystick and port values come from
asynchronous device discovery, so they need a list model filled by the
discovery worker rather than a caption change.

Enforcement: `tests/host/l10n/control_l10n.c` reports a `MODEL ...
control:state-button` finding for every visible push button whose caption
ends in a state, on every page and dialog, in English and Italian and both
schemes (`test_control_lane.py`, `test_control_ui.py`). Error wording: a
failed Apply caused by an unreadable settings file now keeps the read error
("Settings could not be read. Your saved preferences have been kept.")
instead of replacing it with the disk-space advice meant for write failures.
