# fx-l10nfit: translated text fits its control

Directive fx-l10nfit (lead prompt of 2026-11-13; owner trial of the Italian UI
on real hardware: "some words are longer and spill out of the elements").
Branch `wt/fx-l10nfit` from `wt/beta-img44`. Host evidence only; the image and
the hardware check belong to the lead.

## Sources

- Windows UX guide, Layout
  (<https://learn.microsoft.com/en-us/windows/win32/uxguide/vis-layout>):
  "For controls that are sized based on their text, include an additional 30
  percent (up to 200 percent for shorter text) for any text that will be
  localized"; "Extend static text controls, check boxes, and radio buttons to
  the maximum width that will fit in the layout"; "Size controls to avoid
  truncated data ... Size list view columns to avoid truncated data"; labels
  above or left-aligned beside their controls are the localisable layouts.
- Terminology: `docs/design/localization.md` section 7 (Windows 98/XP Italian,
  owner decision 2026-11-09) and the Microsoft Italian terminology collection
  (<https://learn.microsoft.com/globalization/reference/microsoft-terminology>).
- Earlier lanes: `docs/validation/fx-l10n-cp.md`, `fx-l10n-desk.md`,
  `fx-l10n-apps.md` (their audit `tests/host/l10n/layout_audit.h` compared
  widget boxes only where a label ran into another control).

## Root cause

1. `du_render` (and every dialog) clips each control to its box. The boxes
   were laid out for the English text, so a longer Italian caption was cut
   (labels, check boxes, radio buttons) or drawn to the very edge of, or
   past, its button. The earlier audit accepted a label wider than its box
   when nothing else was in the way, although the pixels were cut.
2. Text drawn by the shell and by canvas paint hooks (About tabs, DOS Box
   property sheets, Setup pages, status bars, list columns) used fixed pixel
   widths.
3. Nothing measured the rendered text: 30 px of margin in English says
   nothing about Italian.

## Decisions

| # | Decision | Why |
|---|---|---|
| F1 | `du_fit_labels()` (`apps/libdeskui/widgets.c`), called by `du_render`, `du_render_dialog` and Setup's own render: a push button with less than 4 px each side of its label grows to 7 px each side; a check box, radio button or static label whose text is wider than its box grows to the text. Growth goes into free room: right, or left for a button of a right-aligned row; push buttons in the way move along; nothing leaves its group box, tab page, dialog or window | the Windows rule quoted above; one rule for every window, dialog and property page instead of per-page patches |
| F2 | A caption stopped by its own field (edit, combo box, slider, progress bar) moves the left edge of that field and of the fields aligned with it; a field keeps at least half its width and 48 px | "label beside control" rows: the caption column widens, the fields stay aligned |
| F3 | A static label whose box holds two lines or more wraps when one line is not enough (no mnemonic) | Windows static controls wrap (SS_LEFT); several pages already reserve two-line boxes |
| F4 | Status-bar panels: a panel whose text does not fit takes room from panels that have it (the flexible last panel first) | a translation was shortened with an ellipsis beside a half-empty panel |
| F5 | Lists sized from their items where the items are fixed, translated names: Control Panel category pane, Appearance item list, Sounds event column, Startup location column, Scheduled Tasks headers; Font dialog style column (the dialog widens); Color and Browse for Folder buttons; form dialogs widen for a one-line instruction (Mail account properties); About tabs; Files toolbar captions clear the drop-down arrow; Task Manager button rows; DOS Box offer buttons share their row; 3D demo shading button | `du_list_text_width()` is the helper; English values are the minimum, so English does not move |
| F6 | A label that fits is never touched. English layouts are unchanged; the exceptions were themselves wrong: 8 desktop frames of the large and extra-large High Contrast schemes (labels cut by the larger font now fit) and the Setup "failed" page (see F8) | directive: English pixel-identical unless it was itself wrong |
| F7 | Italian wording changed only where the text cannot fit a fixed screen or was far longer than the Windows wording (table below) | directive, owner's Windows 98 terminology rule |
| F8 | Setup `info_rows()` drew the rows after a missing value 17 px lower per missing row than `info_height()` counted: the State row was painted below its box over the next paragraph, in English too. Fixed; `failed` and `it-failed` re-recorded | found on the Italian review frames |
| F9 | The automated check records the rendered text itself (below) instead of comparing widget boxes | covers shell and canvas text, dialogs and every future harness without a per-surface audit |

### Italian wording changes

| Where | Before | After | Reason |
|---|---|---|---|
| Accessibility settings (5 check boxes) | `Usa scelta rapida (premere MAIUSC cinque volte per attivare o disattivare Tasti permanenti)` and the four similar ones, 522-656 px in a 500 px page | `Usa scelta rapida (premere MAIUSC cinque volte)` etc. | the Windows accessibility settings dialogs keep the check box short ("Use shortcut") and the feature is named by the dialog title, as it is here; the key combination stays in the label |
| Recycle Bin properties | `... Rimuovi i file immediatamente quando vengono eliminati.` | `... Rimuovi i file subito dopo l'eliminazione.` | 495 px in a 462 px sheet |
| ScanDisk | `Salva i frammenti persi come file`, `Copia i file con collegamenti incrociati` | `Salva i frammenti persi`, `Copia i file incrociati` | two check boxes share one 396 px row |
| Setup, Finished | `Arresta il sistema` | `Spegni` | 75 px button beside the restart countdown; the logon screens already use the XP term Spegni (fx-l10n-desk L11) |
| Setup, Components | `Giochi shareware: ...`, `Strumenti di sviluppo: ...`, `Soundfont General MIDI per la musica dei giochi Windows`, `Spazio richiesto: ... disponibile sul disco 0` | `Shareware: ...`, `Sviluppo: ...`, `Soundfont General MIDI per i giochi Windows`, `Richiesti: ... liberi sul disco 0` | the 640x480 page has no room for three more wrapped rows: the last row was drawn over the space line and the Restore defaults link |
| DOS Box wizard | `%s (non installato in questo computer)` | `%s (non installato)` | 431 px in a 392 px fixed sheet |
| Music status bar | `PgSu/PgGiù: precedente/successivo` | `PgSu/PgGiù: prec./succ.`; the hint is dropped when the window is too narrow | status-bar hint, 557 px in 550 |
| Control Panel notes | Date/Time battery clock, Add/Remove inventory, game port error, style sheet hint, System Configuration (2) | a few words shorter each | single-line notes 3-26 px wider than the page |

## The automated check

- `apps/desktop/theme.h` declares the host-only hooks `DESK_TEXT_AUDIT*`
  (compiled out unless `-DCIUKI_TEXT_AUDIT`; the guest never has them). The
  text painters (`desk_paint_text_n_aa`, libdeskui `text_font_rows`), the
  two ellipsis functions and the button, tool button, tab, group and check
  box painters report every text run with its clip rectangle, every
  ellipsis and every label wider than its control.
- `tests/host/l10n/fit/clang` is a compiler shim: put first on `PATH`, it adds
  the define to every compile and links the recorder
  `tests/host/l10n/fit/text_audit.c`, which also ends a frame whenever the
  harness writes `<frame>.xrgb`. The existing lane harnesses therefore need no
  change and every future one is covered.
- `tests/host/l10n/fit/analyse.py` compares English and Italian frame by
  frame: Italian may not add a text cut by its clip rectangle (a run counts
  as cut only if no paint showed it whole), shortened with an ellipsis, or
  wider than its control. Text identical in both languages is content (file
  names), not translation. Taskbar buttons are shortened by design
  (`DESK_TEXT_AUDIT_SCOPE`).
- `tests/host/l10n/test_fit.py`: (1) `fit_labels_test.c`, the unit test of
  F1-F2 (does not build on the old code: no `du_fit_labels`); (2) the four
  lane suites under the shim, 0 Italian findings allowed (the old code
  reports the Font dialog style list, the Color dialog buttons, the Control
  Panel category pane, Appearance and Sounds lists and three cut labels);
  (3) the analyser's rules on a synthetic log.
- `tests/host/l10n/fit/sweep.sh` is the finder, not a gate: it runs existing
  host suites in English and in forced Italian with soft assertions, prints
  the findings and keeps a PNG of every distinct window the harnesses
  rendered. It found the dialogs, property sheets and applets the lane
  harnesses do not render.

## Evidence

See `build/codex/fx-l10nfit.md` for the numbers of the last run, the list of
surfaces reviewed, the before/after frames and the open items.
