# beta-img52: desktop host suite after the night merges

Integration branch `wt/beta-img52`. The full desktop host suite failed after
the merges of fx-tabnav, fx-gaps-a/b, fx-explorer, fx-props, fx-midisf,
fx-midicustom and their review rounds. Each failure was rerun alone; the
causes fall into five classes. Host evidence only; no image, QEMU or hardware
behaviour is claimed here.

## Sources

- Wine `dlls/user32/dialog.c`, `DIALOG_IsAccelerator`
  (<https://github.com/wine-mirror/wine/blob/master/dlls/user32/dialog.c>):
  a push-button mnemonic sends `BM_CLICK`; Wine `dlls/user32/button.c`
  (<https://github.com/wine-mirror/wine/blob/master/dlls/user32/button.c>):
  `BM_CLICK` sends `WM_LBUTTONDOWN`, which calls `SetFocus` on the button.
  The mnemonic therefore moves the focus to the button, as fx-tabnav
  implemented (`docs/design/keyboard-navigation.md`).
- Microsoft, `CABINETSTATE.fFullPathTitle`
  (<https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/ns-shlobj_core-cabinetstate>):
  the full path in the title bar is an option; Windows 98 Explorer shows the
  folder name by default. fx-explorer implemented this (`FM_FULL_TITLE`).
- Windows 98 Multimedia Properties: the Audio tab holds playback and
  recording; the MIDI output is the MIDI tab's Single instrument choice
  (`docs/validation/fx-midicustom.md`, Resource Kit chapter 12 references
  there).
- libdeskui `dialog.c`: the file dialog's overwrite/name prompt is a modal
  panel over the dialog (the message box Windows shows over Open/Save); its
  Tab order is `F_SUB_EDIT, F_SUB_YES, F_SUB_NO, F_SUB_CANCEL` only.

## Decisions

1. **gcc-only build errors (real defects).** `test_v3` and
   `test_native_production_model` compile with `cc` (gcc) and `-Werror`:
   misleading indentation in `apps/files/transfer_ui.h`,
   `apps/files/operations.inc`, `apps/libdeskui/commdlg.c`, and
   `-Wformat-truncation` in `fm_type_verbs`, where a registry key could be
   silently truncated. The statements are split; the verb key builders now
   skip a verb whose key would not fit instead of querying a truncated key.
2. **Test helper side effects (fx-tabnav).** `tests/host/desktop/tabnav_walk.h`
   (called by `at_save`, `at_tap`, `at_click`) left the walk's focus damage in
   `u->dirty`/`u->invalid` although it restores the focus; dirty-region
   assertions (Music) then saw damage the application never caused. The
   walk now restores the damage state. It also treated the file dialog's
   modal confirmation panel as if the whole dialog were tabbable; it now
   scopes the reachability check to the panel's controls, like the
   production Tab order.
3. **Stale partial redraw exposed by that leak (real defect).** The Display
   Settings monitor preview is painted by the page and its aspect follows the
   display information. `cp_display_refresh` changed the geometry (for
   example Refresh with no display information) without invalidating the
   preview; a partial render kept the old bezel. The old pinned frame
   `control-adapter-unavailable` recorded that stale image. The refresh now
   invalidates `CP_MONITOR_BOX` (shared with the painter in `control.h`) when
   the geometry changes, and `control_modes_test.c` checks that the partial
   render equals a full repaint (fails on the old code). The frame is
   re-pinned to the full-repaint image.
4. **Layout defects found by the audits (real defects).**
   - Accessibility Options > General (fx-gaps-a added a third Notification
     row): the two-line SerialKey note crossed the bottom of its group box in
     every scheme and language. The three groups now share the 40..328 band
     (Automatic reset 84 px, Notification 108 px, SerialKey 80 px with the
     original inner offsets).
   - Files status bar: the zone panel (fx-explorer) was a fixed 120 px and
     clipped the Italian "Risorse del computer". Its width now comes from the
     translated zone names (minimum 120 px, so English frames are unchanged).
5. **Expectations made stale by intended merged behaviour (tests updated).**
   - Sounds/Multimedia test: the Audio tab no longer has a preferred-MIDI
     combo (fx-midicustom); the test now asserts its absence and checks the
     MIDI tab's Single instrument list (wavetable, FM, detected port).
   - Task Manager test: after Alt+S the focus is on Switch To (fx-tabnav,
     Windows `BM_CLICK`); the test asserts that and refocuses the list before
     checking Delete.
   - Files replay: the title is `Files - Ciuki` (fx-explorer default); the
     full path is asserted absent.
   - Pinned frames re-pinned after review of the rendered PNGs: the four
     Control Panel Multimedia frames (Audio/MIDI/SoundFonts tab strip and
     MIDI settings button of fx-midisf/fx-midicustom), the four
     Accessibility General frames (fix 4), `control-adapter-unavailable`
     (fix 3).

Tests that the lead's later commits had already fixed (i686 objects/links,
pwst i686 units, icon inventory `.rmi`, system icons setUpClass) pass alone
without changes here.

## l10n suite (same snapshot)

The lint rules are unchanged; each finding was either marked for translation
with an Italian entry or, when it is not user text, marked `l10n-ignore`
with the reason on the line.

- Marked and translated: the Help viewer's Options menu (fx-winhelp:
  `menu:help-options` items and the `&Opzioni` bar title, mnemonics unique
  in Italian), the New Shortcut wizard buttons in Files (`< &Indietro`), the
  NetSurf HTML Help fetch errors (fx-winhelp, `sdk/netsurf/po/it.po`).
- `l10n-ignore`: the CiukiDOS display-path prefix (product name and drive),
  the Files icon-position file signature, the WinHelp/HTML Help Win32
  command line, the "CiukiOS Wavetable Synth" device name (kept English like
  the other product names), profile paths in `desktop.c`, the `CiukiOS (C:)`
  volume label in the folder browser, an HTTP header.
- Layout: the Files Folders tree truncated "Pannello di controllo" at depth 2
  (fx-explorer added Control Panel and Printers under My Computer). Windows
  98 trees do not ellipsize, so the default splitter position now leaves the
  depth-2 names whole in the active language (English stays at 180 px).
- `test_accountsui_target.test_i686_frames` passes alone at HEAD.

## Found by the full desktop run

- `files.view` now carries six flags (fx-gaps-b: single click, separate
  windows; four-flag files are still read): the per-user round-trip test
  expects `001000`.
- `build_desktop.py` links the shared printing code into Help too
  (fx-gaps-b Help printing): the WordPad registration test names it.
- Payload/provenance tests need `build/desktop` and the SDK rebuilt from the
  edited sources (canonical build); `test_control_providers` baseline mode
  only runs while `apps/control` differs from HEAD.
