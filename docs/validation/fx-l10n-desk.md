# fx-l10n lane `desktop`: the Italian desktop shell, common dialogs and logon

Directive: `docs/directives/fx-l10n.md`, lane 2 (`desktop`). Contract, macros
and glossary: `docs/design/localization.md` (lane `infra`). Scope:
`apps/desktop` (shell, Start menu, taskbar, tray, notification service and
history, dialogs, Run, Find, Properties, Recycle Bin, AutoPlay, desktop icons,
session/shut-down/log-off flows, first boot), `apps/libdeskui` (common dialogs,
buttons, file dialog, message boxes, edit menu, key names, tooltips) and
`apps/logon` (Welcome, password, locked, Ctrl+Alt+Del menu, Turn off computer,
shutting down, safe to turn off, enrollment, Safe Mode).

## Sources

- Glossary and style: `docs/design/localization.md` section 7 (binding), from
  the Microsoft Language Resources and terminology collection
  (<https://learn.microsoft.com/globalization/reference/microsoft-style-guides>,
  <https://learn.microsoft.com/globalization/reference/microsoft-terminology>):
  imperative commands (Apri, Salva, Chiudi), infinitive instructions ("Fare
  clic su..."), impersonal errors ("Impossibile..."), sentence capitalisation.
- Windows 98 / XP Italian wording reused where the screen copies a Windows
  screen: Chiudi sessione di Windows (Standby, Arresta il sistema, Riavvia il
  sistema, Riavvia in modalità MS-DOS, here "modalità CiukiDOS"), the XP
  Welcome screen ("Per iniziare, fare clic sul nome utente", "Digitare la
  password", "Spegni computer" with Spegni / Riavvia / Annulla), the
  Protezione di Windows menu (Blocca computer, Disconnetti..., Arresta il
  sistema..., Gestione attività), common dialog labels (Cerca in, Nome file,
  Tipo file, Trova successivo, Sostituisci tutto, Maiuscole/minuscole,
  Colori di base, Colori personalizzati, Tonalità/Sat/Lum, Carattere, Stile,
  Dimensione, Barrato, Sottolineato, Esempio, Script) and the Accessibility
  names (Tasti permanenti, Filtro tasti, Segnali acustici, Tasti per mouse,
  Contrasto elevato).
- gettext practice for whole sentences, plurals and contexts:
  <https://www.gnu.org/software/gettext/manual/html_node/Preparing-Strings.html>,
  <https://www.gnu.org/software/gettext/manual/html_node/Plural-forms.html>,
  <https://www.gnu.org/software/gettext/manual/html_node/Contexts.html>.
- Italian keyboard key names in menus (Invio, Canc, Maiusc, Fine, Su, Giù):
  the Microsoft Italian keyboard terminology above.

## Decisions

| # | Decision | Why |
|---|---|---|
| L1 | Every user-visible literal of the three directories is marked; `scripts/l10n.py lint --area desktop` reports 0 (baseline 1383). Diagnostic and protocol strings (serial records, crash files, MCI commands, registry keys, profile folder names, file-system paths, identities stored in settings) carry `/* l10n-ignore */` | directive: kernel/serial/log texts stay English; identities must not change with the language |
| L2 | Lint exclusions in `config/l10n.json`: `classic_schemes_data.h` (generated, "do not edit"), `credits.inc` (component names, versions, licences), `ui_fonts.h` (generated), `fault_text.h` and `win32_crash.c` (register dumps shared with the English crash file), `cdplayer.c`/`cdplayer_model.h` (a Win32 PE without the native catalog runtime, see open items) | data or diagnostics, not UI copy |
| L3 | Shared English data tables (settings categories/applets, launcher labels, appearance items, classic and high-contrast schemes, keyboard layouts, pointer schemes, credit groups, the USB notice) keep their English values; their msgids live in `apps/desktop/l10n_shared.inc`; the shell translates at use, other components with `D_("desktop", label)`. A literal `&` is written `&&` in the msgid (`Taskbar && Start Menu`): `shared_label()` escapes and unescapes | the tables are identities and are parsed by host tests; headers cannot expand `_()` |
| L4 | Desktop-private headers translate through `desk_tr.h` (`DESK_TR(N_("..."))`, always the `desktop` domain); `libdeskui/power_refusal.h` uses the `libdeskui` domain | the check refuses `_()` in headers |
| L5 | Menus whose keys came from the English-only `access_keys` table (desktop, New, Arrange, icon, window, right-drag) now carry `&` in their labels through `item_text()`, contexts `menu:<name>`; English underlines the same letters | Italian labels need Italian keys; the check enforces unique keys per menu |
| L6 | Dialog letter keys follow the label shown: `label_key()` maps the PC/AT set-1 letter scan codes to the label's accelerator (Shut Down, End Task, low-disk and Yes/No confirmations, Run Browse, About Licences, power Force). English keeps S R B C H, Y/N/E, C, B, L, F | the old code compared fixed scan codes, so an Italian label would underline one key and react to another |
| L7 | Sentences built from fragments were rewritten as whole sentences or plurals: battery level, low disk, power refusals, Force texts (restart/turn off variants), Automatic Skip Driver (was/were), game data export, update notice, logon texts with or without the owner's name, network state, volume (muted) | word order and agreement differ in Italian; English output is unchanged |
| L8 | Comparisons with English texts were made language-independent: logon `status_class` compares the translated status, the shell's Recycle Bin icon, the file dialog's "My Computer" entry, the Graphics notice, the network-offline icon, the applet/launcher icon lookup by window title, reserved notification names (English and translated) | these silently broke under translation |
| L9 | Notification sources of the shell keep an English identity (`s.app`, used for mutes); the panel and the mute menu show its translation | a language switch must not reset the user's mutes |
| L10 | Names created on disk follow the session language like Windows: Nuova cartella, Nuovo documento di testo, Nuova immagine bitmap, Nuovo collegamento, Collegamento Internet. Profile folder names (Desktop, Documents, Start Menu) stay English | Windows 98 Italian creates localized new-item names; profile paths are identities |
| L11 | Logon buffers grew for Italian (status 256, refusal 256, paragraph 400 bytes); the Turn off computer buttons use XP's short Spegni / Riavvia | no truncation |
| L12 | Product and program names stay (CiukiOS, CiukNote, CiukIDE, Files, NetSurf, DOS Box, WordPad, CiukPaint, ScanDisk, FreeCell, Hearts, game titles); the tagline stays English | directive and glossary |
| L13 | The 2D acceleration notice text ("2D acceleration: YES ...") stays English | diagnostic parsed by the self-test and splash tests; same rule as the boot log |

## Tests

- `tests/host/l10n/test_desktop_lane.py` (new): lint zero and complete
  catalogs for `desktop`, `libdeskui`, `logon`; every shared-table label listed
  in `l10n_shared.inc`; the production shell rendered in 16 modes (Start menu,
  Settings and Documents menus, desktop/icon/window menus, Shut Down, Run, a
  confirmation, low disk, notification panels, history, End Task, About
  General/System/Credits), the libdeskui dialogs (Open, Save As, message
  boxes, Find, Replace, Font, Color, Browse for Folder, input box) and 15
  logon screens, each in English with no catalog, explicit English and
  `LC_ALL=C` (pixel-identical) and in Italian (different); the Shut Down
  accelerators and the logon status classes (regression: fails on the old
  code, which compared fixed scan codes and English status prefixes).
- Review copies: `build/codex/fx-l10n/desk/*.png` (`CIUKI_L10N_SHOTS`).
- Updated source-parsing tests (intended changes, no golden changed):
  `tests/host/desktop/test_icons.py` (labels may be `N_()`/`_()` wrapped),
  `tests/host/desktop/test_notify.py` (titles may be `_()` wrapped),
  `tests/host/test_splash_progress.py` (Graphics title translated).

## Open items

- `apps/desktop/cdplayer.c` is a Win32 PE (CDPLAYER.EXE): it cannot use the
  native catalog runtime; its Italian UI needs Italian Win32 resources or a
  kernel32-side catalog reader. Excluded from the lint, follow-up.
- The Control Panel, Files and Task Manager show some of the shared labels
  (schemes, appearance items, layouts, pointer schemes, sound events, cursor
  roles, wallpaper patterns, theme descriptions, power schemes): their
  Italian is in the `desktop` catalog; the control and apps lanes translate
  them with `D_("desktop", label)` (`Taskbar && Start Menu` escaped).
- Start-menu shortcut files seeded on disk (`CD Player.lnk`, group folders)
  keep English file names.
