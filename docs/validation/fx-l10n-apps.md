# fx-l10n lane 4 (`apps`): Italian for the applications

Directive `docs/directives/fx-l10n.md` lane 4 (owner decision 2026-11-09: a
complete, well-made Italian for the whole OS). The runtime, the tools and the
glossary are the infra lane's (`docs/design/localization.md`); this record
covers the applications.

## Scope

Domains (each directory is one gettext domain, catalog `<dir>/po/it.po`):
`files`, `ciuknote`, `wordpad`, `paint`, `accessories` (Calculator, Character
Map, Clipboard Viewer, Clock, Volume Control, Image Viewer, Sound Recorder,
Phone Dialer, Direct Cable Connection, Briefcase, System Configuration
Utility, ScanDisk, Quick View, Log Viewer, Help viewer and the built-in help
topics), `mplayer`, `music`, `games` (Solitaire, FreeCell, Hearts,
Minesweeper), `terminal`, `ciukide`, `update`, `dosbox`, `serial`, and three
new domains: `gfxdemo` (Graphics Demo), `demo` (Ciuki Demo) and `sshshell`
(`apps/sshd/shell`, ciuki-shell). `apps/lua` and `apps/tcc` have no UI of
their own. `hwreport` is in the `apps` lint area of `config/l10n.json` but
belongs to the control lane.

## Sources

- Glossary and style: `docs/design/localization.md` section 7 (Windows 98/XP
  Italian terminology), built by the infra lane from the Windows 98 Resource
  Kit and the Microsoft Italian terminology.
- Microsoft localization style guides (Italian):
  <https://learn.microsoft.com/en-us/globalization/reference/microsoft-style-guides>;
  Microsoft Terminology: <https://learn.microsoft.com/en-us/globalization/reference/microsoft-terminology>.
  Applied: imperative for commands and buttons (Apri, Salva, Annulla),
  infinitive for instructions ("Fare clic su..."), impersonal errors
  ("Impossibile aprire il file:"), questions as "Salvare le modifiche?",
  sentence case, no Lei/tu in system messages.
- Windows Italian program and menu names: Blocco note (CiukNote keeps its
  name), WordPad and Paint menus (`&File`, `&Modifica`, `&Visualizza`,
  `&Inserisci`, `F&ormato`, `&Immagine`, `&Colori`, `&?`), Calcolatrice,
  Mappa caratteri, Lettore multimediale, Registratore di suoni, Composizione
  numeri, Valigetta, Solitario, Prato fiorito, Cuori, FreeCell.
- GNU gettext plural forms (Italian `nplurals=2; plural=(n != 1)`):
  <https://www.gnu.org/software/gettext/manual/html_node/Plural-forms.html>.

## Decisions

1. **Marking.** `_()` in `.c` and `.inc`; `N_()`/`NC_()` in static tables,
   translated at use; headers use `D_("<domain>", N_(".."))` (the check
   forbids `_()` in headers, and several headers of `files` and `dosbox` are
   included by the desktop and Control Panel, so the domain is explicit).
   Menu templates are copied into the app's mutable arrays and translated
   once (`translate_items`, `games_translate_items`); contexts
   `menu:<program>-<menu>` make the build check refuse duplicate
   accelerators per menu, also in directories with several programs.
2. **Whole sentences.** Literals glued to macros (`"limit " CN_LIMIT_TEXT "
   bytes"`) became `%s` arguments; `"%s", n == 1 ? "" : "s"` became `P_()`;
   sentences built from a translated word ("pass %s", "%s level") became one
   msgid per case. English output is byte-identical except three English
   grammar fixes that the plural forms brought: Hearts "You take the trick."
   (was "You takes"), Music Player "1 track" (was "1 tracks") and Terminal
   `dir` "1 entry" (was "1 entries").
3. **Internal English.** Strings that are stored, compared, sent or used as
   keys stay English and are translated only where they are shown:
   Minesweeper's default best-time name "Anonymous" (file format), registry
   and PIF keys, settings values, OLE stream names, RTF control words, AT
   commands, Kermit/XMODEM wire texts, test checkpoints, serial evidence and
   log lines (`/* l10n-ignore */`). Names the file manager creates on disk
   (Nuova cartella, Copia di ..., Collegamento a ...) are created in the UI
   language, as Windows Italian does; the Recycle Bin, Desktop, Favorites
   and Links folders keep their English paths.
4. **Help content.** The 51 built-in topics (`help_topics.c`) keep the
   English table as msgids (topic ids, link targets and markup unchanged)
   and are translated at use (`help_title`, `help_keywords`, `help_text`);
   the search treats UTF-8 bytes as word characters.
5. **Terminal.** The 80x25 cell grid stored one byte per cell, so accented
   letters printed `?`: the twelve Italian accented letters (à è é ì ò ù and
   capitals) are kept as cell codes 0x14..0x1F and drawn and copied as UTF-8.
   C library error texts go through the terminal catalog (`term_strerror`).
6. **Phone Dialer.** DIALER.EXE is a freestanding Win32 program without libc
   or the intl runtime: its marked strings are translated by `dtr()` from a
   Windows-1252 table at the end of `dialer.c`, selected by
   `GetUserDefaultUILanguage()` (0x0410 on the Italian image, infra lane).
   The table is generated from `apps/accessories/po/it.po`;
   `tests/host/l10n/test_apps.py` fails when it drifts
   (`CIUKI_L10N_WRITE_DIALER=1` regenerates it).
7. **Layout.** Controls grow to the Italian text with the English size as
   the minimum, so English frames are unchanged: Calculator angle radios,
   Files toolbar and columns, WordPad find/replace bar, print preview
   buttons and page-setup labels. Two short forms where a fixed width could
   not grow: WordPad paragraph alignment "Giustif." and the Paint status
   hints. Truncation with an ellipsis that the toolkit already applies to
   list columns (Files "Tipo", Help contents tree, Log Viewer list) is left
   as in Windows.

## Tests

- `tests/host/l10n/test_apps.py`: renders CiukNote, WordPad, Paint,
  Calculator, Minesweeper and Files from the production sources in English
  (`LC_ALL=C`), Italian without catalogs (must equal English) and Italian
  with the compiled catalogs (menus and dialogs must differ); lint of the
  lane's directories at zero (fails on the old code: 3163 unmarked literals);
  catalogs complete; Italian menu-bar names; dialer table in sync.
  Review copies: `CIUKI_L10N_SHOTS=build/codex/fx-l10n/apps/renders`.
- Module suites of every app, unchanged English goldens; results in the lane
  report `build/codex/fx-l10n-apps.md`.

## Open

- libc `strerror` is English outside the Terminal (dialogs that print
  `strerror()` in Files, CiukNote, ciuki-shell); a translated helper in
  libciuki would serve every program.
- `sdk/libdisk` `scandisk_text()` prints English into ScanDisk.
- libdeskui buttons (OK/Cancel/Apply of property sheets) and the desktop's
  `fm_disk_tools` labels belong to the desktop lane.
- QEMU evidence: the Italian image must show these programs in Italian; see
  the lane report.
