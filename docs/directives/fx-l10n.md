# fx-l10n: complete Italian language for the whole OS

- **Written:** 2026-11-09 19:55 by the lead.
- **Owner decision (2026-11-09 19:45, 19:50):** "aggiungiamo il locale IT completo di tutto l'OS, Lingua Italiana completa e fatta bene", in img34. The language is chosen in Setup; the trial hardware image starts in Italian; English stays available. The project name and the tagline `Classic computing, one woof at a time.` stay English. Dev diary `2026-11-09-01`.
- **Base:** `wt/beta-img34` (after fx-notify merges, lanes rebase). Worktrees `/home/peronslayer/Desktop/CiukiOS-wt-fx-l10n-<lane>`.
- **Research first, recorded in `docs/design/localization.md`:** how Windows 98 Italian and Windows 2000/XP MUI select and load the UI language (resource language, `GetUserDefaultUILanguage`, LCID 0x0410, code page 1252/850 for DOS), gettext/PO practice (msgctxt, plural forms for Italian `nplurals=2; plural=(n != 1)`), the existing CiukiOS regional model (`sdk/libciuki/regional_model.h` `reg_locale` it_IT, `apps/control/regional.inc`, `apps/setup/catalog.c` keyboard 142), what upstream components already ship in Italian (Wine resources `*.rc` with `LANG_ITALIAN`, NetSurf `resources/it/Messages`, FreeCOM/FreeDOS NLS Italian, Liberation/Inter glyph coverage for à è é ì ò ù), and a **glossary** of Windows 98 Italian terminology (Risorse del computer, Documenti, Cestino, Pannello di controllo, Esegui…, Trova, Chiudi sessione, Arresta il sistema, Gestione periferiche, Proprietà, Annulla, Applica, Sfoglia…, Risorse di rete, Accessori, Blocco note, …) used by every lane.

## Lanes

1. **`infra`** (first; others start from its interface):
   - a message-catalog system for native C programs: source strings stay English in code, marked with a macro (`_("...")`, `N_()` for static tables, context variant for ambiguous words); catalogs `it.po` per component compiled at build time into a compact binary catalog in the image (`/System/Locale/it/*.cmo` or similar, deterministic, part of the SFC identity); lookup by the session's UI language with English fallback; plural support; UTF-8 (the desktop fonts cover Italian accents — verify);
   - the UI language as a per-user setting (profile) with a machine default; Setup asks the language first (Italiano / English) and writes the machine default; Control Panel "Regional and Language Options" (existing regional page) gains "Display language" (applies at next logon, like XP);
   - `LANG`/`LC_MESSAGES` for native processes, Win32 `GetUserDefaultUILanguage`/`GetUserDefaultLCID`/`GetSystemDefaultLCID` = 0x0410 when Italian (Wine then loads its Italian resources where present), DOS VMs code page 850 and FreeCOM Italian NLS when Italian;
   - tooling: `scripts/l10n.py extract|check|stats` — extracts every marked string, fails the build (`make build-full`) when the Italian catalog misses a string, has unused entries, broken format specifiers or accelerators; plus a **lint that finds unmarked user-visible English strings** in apps/ (string literals passed to the UI toolkit/draw/text functions) so nothing is left untranslated;
   - the trial hardware image (`build_image.py --boot-cfg` chain) sets the machine default to Italian.
2. **`desktop`**: desktop shell (Start menu, taskbar, tray, notifications incl. fx-notify, dialogs, logon/welcome/lock/shutdown screens, first boot, Run, Find, properties sheets, Recycle Bin, AutoPlay), libdeskui common dialogs and buttons.
3. **`control`**: Control Panel and all applets, Task Manager, System Tools (Disk Management, ScanDisk, Defrag-like, Scheduled Tasks, System Information, Resource Meter, msconfig, regedit), Device Manager/hardware dialogs, network/sharing UI, printers.
4. **`apps`**: Files, CiukNote, WordPad, Paint, accessories (Calculator, Character Map, Clipboard, Clock, Mixer, Media Player, Sound Recorder, Viewer, Help topics and help content), games' UI texts, Terminal, CiukIDE, hwreport, update tool (`ciuki-update` messages), ciuki-shell help.
5. **`setup-ext`**: Setup CD UI and texts (incl. the language page), CD autorun, NetSurf Italian messages and its UI chrome, Win32 locale plumbing tests (Wine resources), CiukiDOS/FreeCOM Italian messages and `COUNTRY=039` defaults when Italian, release notes/readme shipped in the image if any.

## Quality rules

- Italian "fatta bene": natural, consistent with the glossary and Windows 98 Italian; imperative forms for buttons/commands as Windows (Apri, Salva, Chiudi), Lei form avoided in favour of impersonal phrasing as Microsoft Italian style; correct accents (perché, è, più), no machine-translation calques; accelerator keys (&) unique per menu/dialog; format strings preserved.
- Layout: every dialog/window checked for overflow with the longer Italian texts (host-rendered screenshots per lane in `build/codex/fx-l10n/<lane>/`); widths adjusted where needed, never truncated text.
- Dates, times, numbers, currency (€), paper size already follow the regional model; verify they use it everywhere.
- Kernel/boot/serial logs stay English (diagnostics, evidence); only user-visible UI is translated.
- Tests: catalog check in the build, per-lane host tests that render key screens in Italian and English, the unmarked-string lint at zero for the lane's area, and the existing suites green (goldens updated only for intended text changes, English goldens unchanged).
- No QEMU, no image builds, no commits by the lanes; the lead integrates, builds and runs QEMU (normal boot in Italian and English, acceptance key cases).
