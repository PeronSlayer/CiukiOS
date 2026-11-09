# fx-l10n lane 3 (control): validation record

Directive `docs/directives/fx-l10n.md`, lane `control`; contract and binding
glossary `docs/design/localization.md` (sections 6 and 7). Worktree
`wt/fx-l10n-cp` (from `wt/beta-img34`, infra lane included). Host evidence
only; QEMU and image evidence belong to the lead.

## Scope covered

| Domain | Directory | Marked strings | Italian |
|---|---|---:|---:|
| control | `apps/control` (Control Panel, every applet incl. Notifications, Regional with Display language, User Accounts, Display, Sounds, Mouse, Keyboard, Network, Power, Date/Time, Add/Remove Programs, Fonts, System, Device Manager, Add New Hardware, Performance, Hardware Profiles, driver packs, Internet, certificates, Content Advisor, dial-up, codecs, game controllers) | 1772 | 1772 |
| systools | `apps/systools` (Disk Management, Scheduled Tasks and Maintenance Wizard, System Information, Resource Meter, System Monitor, device and profile models) | 406 | 406 |
| tasks | `apps/tasks` (Task Manager) | 73 | 73 |
| regedit | `apps/regedit` | 69 | 69 |
| printers | `apps/printers` (Printers folder, spooler notifications) | 89 | 89 |
| libprint | `apps/libprint` (Print, Page Setup, Printer Properties) | 63 | 63 |
| netshare | `apps/netshare` (Network Neighborhood and Sharing window) | 67 | 67 |
| sysrecovery | `apps/sysrecovery` | 0 | (no UI: registry ids, SFC/ScanDisk logs) |

`scripts/l10n.py lint --area control --max 0`: 0 unmarked literals (baseline
2219). A stricter private scan (single capitalised words and format strings
that the shared lint skips) also reaches 0; the remaining unmarked literals
are file names, registry keys, protocol data, log lines and the tagline,
annotated `/* l10n-ignore: ... */` with the reason.

`apps/hwreport` and `apps/serial` are in the `apps` area (`config/l10n.json`,
directive lane 4) and were left to that lane to avoid two lanes editing one
catalog.

## Sources and decisions

- Terminology: the binding glossary of `docs/design/localization.md` §7
  (Windows 98/XP Italian). Additional Windows 98/XP Italian terms used here,
  checked against the Italian Windows 95/98 accessibility guide
  (https://www.auxilia.it/application/data/uploads/5cc099bb0fdea.pdf) and the
  access.cpl reference (https://oreilly.com/library/view/windows-xp-in/0596002491/re43.html):
  Tasti permanenti (StickyKeys), Filtro tasti (FilterKeys), Segnali acustici
  (ToggleKeys), Segnali visivi (SoundSentry), Mostra suoni (ShowSounds),
  Contrasto elevato, Controllo puntatore (MouseKeys); Task Manager XP:
  Applicazioni/Processi/Prestazioni, Termina operazione, Passa a, Nuova
  operazione, Nome immagine, Utilizzo CPU; IE options: Supervisore contenuto,
  Siti attendibili, Siti con restrizioni, Intranet locale; Printers:
  Sospendi stampa, Elimina documenti in stampa, Utilizza stampante non in
  linea; Power: Combinazioni risparmio energia, Standby, Sospensione;
  Add/Remove: Installa/Rimuovi, Disco di ripristino; Maintenance Wizard =
  Manutenzione guidata; Scheduled Tasks = Operazioni pianificate.
- gettext practice (https://www.gnu.org/software/gettext/manual/gettext.html):
  whole sentences, never fragments (the patterns `"%s on disk %u"` with an
  action word, `"the printer"` inside a sentence, `"%s controller"` with
  Analog/USB, `"logical "`/`"partition "`, `"Font %s."` and the Cannot-apply
  pair were rewritten as complete messages with identical English output);
  `msgctxt` for homonyms with different Italian (print job state vs dialog
  title "Printing", acceleration None/Full, weekday initials, link state,
  disk-space Unknown, keyboard "Language" vs Content Advisor "Language",
  ordinals before a feminine weekday: *Prima domenica*, *Primo lunedì*).
- Plurals (`nplurals=2; plural=(n != 1)`): the English sources print
  `"(s)"`; to keep English byte-identical the msgid and msgid_plural are the
  same English text and the Italian forms differ (`%u periferica/periferiche`,
  `%u oggetto/oggetti`, `%u volta/volte`, uptime days, codec counts). Where
  English already had singular/plural (`second%s`, `task%s`) real plurals
  replace the suffix.
- Accelerators: every `&` string of a menu or dialog page has a
  `menu:<program> <menu>` or `dialog:<page>` context, so `scripts/l10n.py
  check` proves the Italian keys unique; alternates that replace each other
  in one position carry a context without the prefix (Windows practice:
  "&?" for the Help menu). `scripts/l10n.py` now treats `&` followed by
  whitespace as a literal (`"Date & Time"`, `"Taskbar & Start Menu"` are tab
  and window titles drawn without mnemonic processing); GNU `msgfmt
  --check-accelerators` still counts those two, all other entries pass it.
- Names owned by the desktop catalog (`apps/desktop/settings_catalog.h`
  categories and applets, built-in wallpapers, patterns, pointer schemes and
  roles, appearance items and schemes, sound events, keyboard layouts) are
  shown with `D_("desktop", ...)`: Italian as soon as the desktop lane marks
  them, English until then. Stored identifiers (scheme names, maintenance
  task names, hardware profile "Original Configuration", printer defaults,
  notification app identities used as mute keys, registry root names) stay
  English by design; only their display is translated where a msgid exists.
- Layout: English must not move, so no fixed geometry was changed. Buttons
  whose Italian label is longer grow to the label only when needed
  (`fit()` in `apps/control/app.c`, right-aligned button rows and list
  headers in Task Manager, list headers in Disk Management); English labels
  already fit, so their boxes are unchanged. Elsewhere the Italian text was
  chosen to fit (wallpaper positions Al centro/Affianca/Estendi/Adatta/Riempi
  as in Windows 7 Italian, "Salva..." for scheme Save As, "Perif." for the
  48 px Bound column, "Uso CPU" in the Task Manager status bar).

## Tests

`tests/host/l10n/test_control_lane.py` builds three host harnesses
(`control_l10n.c`: 27 pages and every tab, 75 frames; `tasks_l10n.c`;
`diskmgmt_l10n.c`) and runs them with no catalog, explicit English,
`LC_ALL=C` and Italian:

- English frames are identical in the three English modes (Regional's
  Display language combo shows the session language by design);
- every Italian frame differs from English;
- `layout_audit.h` reports no Italian text-fit problem that English does
  not already have (buttons, check boxes, radios, group titles, tab strips,
  list headers with the 14 px sort arrow, status-bar panels, labels running
  into another control or past the window frame);
- the control-area lint is 0 and the seven catalogs check clean;
- `l10n.accelerators()` treats `& ` as literal.

Review copies: `build/codex/fx-l10n/cp/*-{en,it}.png`.
