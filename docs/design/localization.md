# Localization: the Italian language of CiukiOS (fx-l10n)

Status: lane `infra` of `docs/directives/fx-l10n.md` (owner decision
2026-11-09: a complete, well-made Italian language for the whole OS, chosen
in Setup, trial hardware images start in Italian, English stays available).
This document is the contract the four translation lanes (`desktop`,
`control`, `apps`, `setup-ext`) build on. The project name and the tagline
`Classic computing, one woof at a time.` stay English. Kernel, boot and
serial logs stay English.

## 1. Research

### 1.1 Windows 98: localized editions, one code page

The Windows 98 Resource Kit, appendix A "International Windows 98"
(`build/rskt/wrkappa_1.htm` .. `wrkappa_4.htm`, from the owner's media in
`third_party/mswin98rskt/`):

- Windows 98 shipped as **local editions** (Italian among them); the UI
  language is the edition's, there is no runtime UI language switch. "A
  single installation of Windows 98 will not support more than one Windows
  code page"; the US/Western edition is based on ANSI code page **1252**.
- Setup's *Computer Settings* screen chooses **Regional settings**, which set
  "the local conventions ... date, time, and currency formats. This also
  sets the MS-DOS code page and MS-DOS country settings without changing the
  operating system (OS) language", and the **keyboard layout** (which also
  sets the MS-DOS keyboard layout). `Msbatch.inf [System] locale=L0410`
  selects *Italian (Standard)*; the Italian keyboards are
  `KEYBOARD_00000410,it` and *Italian 142* `KEYBOARD_00010410,it1`.
- "For MS-DOS-based applications and for the MS-DOS prompt, the code page
  installed during Setup is always used"; changing it needs Changecp.exe.
  The default OEM code page of the Western European locales is **850** (the
  US default is 437).

### 1.2 Windows 2000/XP MUI: the UI language is a per-user setting

- `GetUserDefaultUILanguage` returns the UI language of the current user,
  `GetSystemDefaultUILanguage` the install (system) UI language:
  <https://learn.microsoft.com/windows/win32/api/winnls/nf-winnls-getuserdefaultuilanguage>,
  <https://learn.microsoft.com/windows/win32/api/winnls/nf-winnls-getsystemdefaultuilanguage>.
- The user locale (formats, `GetUserDefaultLCID`) is separate from the UI
  language: <https://learn.microsoft.com/windows/win32/api/winnls/nf-winnls-getuserdefaultlcid>,
  <https://learn.microsoft.com/windows/win32/intl/user-interface-language-management>.
- XP's *Regional and Language Options > Languages > Language used in menus
  and dialogs* (MUI) applies **at the next logon**:
  <https://learn.microsoft.com/windows/win32/intl/multilingual-user-interface>.
- LCID/LANGID of Italian (Italy) is **0x0410** (primary language
  `LANG_ITALIAN` 0x10, sublanguage 1): MS-LCID
  <https://learn.microsoft.com/openspecs/windows_protocols/ms-lcid/>.
- `FindResource` looks the resource up for the UI language, falling back
  through the neutral and English entries:
  <https://learn.microsoft.com/windows/win32/api/winbase/nf-winbase-findresourceexw>.

### 1.3 gettext and POSIX practice

- PO files, contexts (`msgctxt`), plural forms, MO binary format, `c-format`:
  <https://www.gnu.org/software/gettext/manual/html_node/PO-Files.html>,
  <https://www.gnu.org/software/gettext/manual/html_node/Contexts.html>,
  <https://www.gnu.org/software/gettext/manual/html_node/Plural-forms.html>,
  <https://www.gnu.org/software/gettext/manual/html_node/MO-Files.html>,
  <https://www.gnu.org/software/gettext/manual/html_node/c_002dformat-Flag.html>.
- Italian: `nplurals=2; plural=(n != 1);` (gettext manual table "Two forms,
  singular used for one only"; CLDR `one: i = 1 and v = 0`,
  <https://www.unicode.org/cldr/charts/latest/supplemental/language_plural_rules.html>).
- Message locale selection: `LC_ALL` > `LC_MESSAGES` > `LANG`
  (POSIX XBD chapter 8, <https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/V1_chap08.html>;
  <https://www.gnu.org/software/gettext/manual/html_node/Locale-Environment-Variables.html>).
- Microsoft Italian terminology and style: Microsoft Language Resources
  (<https://learn.microsoft.com/globalization/reference/microsoft-style-guides>,
  terminology collection <https://learn.microsoft.com/globalization/reference/microsoft-terminology>):
  imperative verbs for commands, infinitive for instructions ("Fare clic
  su..."), impersonal phrasing instead of *Lei*, sentence capitalization.

### 1.4 What CiukiOS already has

- `sdk/libciuki/regional_model.h`: the G24 regional model, `reg_locale()`
  `it_IT`/`en_US`, Italian defaults (`,` decimal, `.` grouping, EUR,
  `dd/MM/yyyy`, `HH:mm:ss`, metric) stored as `regional_*` lines of
  `desktop.cfg`; newlib `setlocale` (`sdk/libciuki/locale.c`) and kernel32
  NLS (`sdk/win32/kernel32/locale.c`, `GetUserDefaultLCID` = 0x0410 when the
  formats are Italian) read it. The desktop passes `LANG=<formats>` to its
  children. Before fx-l10n `GetUserDefaultUILanguage` always returned 0x0409.
- `apps/control/regional.inc`: the Regional Settings page (presets English
  (United States) / Italian (Italy), Number/Currency/Time/Date tabs); it
  said "UI language: English".
- `apps/setup/catalog.c`: keyboards `it` "Italian (QWERTY, 142)" and `us`;
  an Italian keyboard selects Europe/Rome (G1).
- Fonts: the desktop UI faces (Inter, Inconsolata compiled by
  `apps/desktop/convert_fonts.py` into `ui_fonts.h`) cover U+0020-007E,
  U+00A0-00FF and `font_codes.h` extras (‘ ’ “ ” – — € …): every Italian
  letter (à è é ì ò ù À È É Ì Ò Ù) and €. Checked by
  `tests/host/l10n/test_l10n.py` against every translation. The Liberation
  TrueType faces in `/System/fonts` (Win32 GDI) cover Latin-1 and more.

### 1.5 What upstream components already ship in Italian

- **Wine** (the reused DLLs of `build/win32/upper`, Wine 10.0): resources are
  built from `po/it.po` by wrc; measured on the built PEs: `comdlg32.dll`,
  `shell32.dll`, `comctl32.dll` carry resources in language **0x0010**
  (`LANG_ITALIAN`, `SUBLANG_NEUTRAL`) beside 0x0409. They load when
  `FindResource` asks for 0x0410 (the loader then tries the primary
  language 0x0010): section 5.4.
- **NetSurf** 3.11: `resources/FatMessages` has 1251 `it.*` messages
  (`build/external/netsurf-all-3.11/netsurf/resources/FatMessages`); the
  `setup-ext` lane wires the Italian Messages file.
- **FreeCOM**: `third_party/freedos/freecom-master/strings/italian.lng` and
  `italian.err` (the `setup-ext` lane builds the Italian message set).
  FreeDOS `COUNTRY=039,850` is the Italian country/code page pair
  (<http://help.fdos.org/en/hhstndrd/cnfigsys/country.htm>).

## 2. Decisions

| # | Decision | Why |
|---|---|---|
| D1 | Source strings stay English in C; marked with `_()`, `N_()`, `C_()`, `NC_()`, `P_()`, `PC_()` | gettext practice; English needs no catalog and is unchanged by default |
| D2 | Catalog source: `<component>/po/it.po` (PO), compiled at image build into **GNU MO** files `/System/Locale/it/LC_MESSAGES/<domain>.mo` | a documented binary format (Python `gettext`, `msgunfmt` read it); "or similar" of the directive; deterministic writer in `scripts/l10n.py` |
| D3 | One text domain per source directory (`config/l10n.json`), declared by the directory's `l10n.h` | files compiled into several programs keep one domain; the check verifies it |
| D4 | The runtime is a header (`sdk/libciuki/intl_runtime.h`) of **weak** definitions, also archived in `libciuki.a` (`sdk/libciuki/intl.c`) | every in-tree program and host test links it without new source lists; `--gc-sections` drops duplicates |
| D5 | UI language resolution: `ciuki_intl_set_language()`, `LC_ALL`, `LC_MESSAGES`, the session's `desktop.cfg` (`CIUKI_PROFILE_SETTINGS`, then `CIUKI_SETTINGS`) `ui_language=`, the machine `/system/settings/desktop.cfg` `ui_language=`, English | XP model: per-user choice over a machine default; `LANG` stays the G24 formats variable so an Italian-formats English user keeps English menus |
| D6 | The desktop gives every child `LC_MESSAGES=<it_IT|en_US>` (after its `LANG`) | children inherit the session language even without settings access |
| D7 | Setup asks the language first; `Language=it|en` in SETUP.INF; Italian writes `ui_language=it` and the Italian regional formats to the machine `desktop.cfg` | Windows 98 local editions install their locale; XP's install UI language is the system default |
| D8 | Control Panel > Regional Settings > Region: **Display language** (English / Italiano), per user, applied at the next logon | XP behaviour; each language named in itself |
| D9 | Win32: `GetUserDefaultUILanguage` (profile, then machine) and `GetSystemDefaultUILanguage` (machine) return 0x0410 for Italian; `FindResourceA/W` ask for the user UI language | Wine's Italian resources (0x0010) and applications' 0x0410 resources load |
| D10 | DOS VMs: `ciuki_intl_dos_country()` gives 39/850 for Italian, 1/437 for English | the switch the `setup-ext` lane wires into the CiukiDOS NLS and FreeCOM |
| D11 | Accelerators live in the string (`&File`); `&&` is a literal `&`; contexts starting `menu:` or `dialog:` are accelerator groups whose keys must be unique | Win32 convention, already used by libdeskui; translators move the key |
| D12 | Plural rule `n != 1` for both languages (runtime constant) | the only two languages; the check refuses another `Plural-Forms` header |
| D13 | The trial hardware image gets Italian through `scripts/ciuki_language_setup.py --image <trial image> --language it` | the canonical image stays English and unchanged; same pattern as `ciuki_ssh_setup.py` |

## 3. Runtime contract

Header `<ciuki/intl.h>` (`sdk/sysroot-overlay/include/ciuki/intl.h`, in
`docs/developer-api.md`):

- `ciuki_dgettext(domain, msgid)`, `ciuki_dpgettext(domain, context, msgid)`,
  `ciuki_dngettext(domain, one, many, n)`, `ciuki_dnpgettext(...)`: never
  NULL; the translation or the English source (plural: `n == 1 ? one : many`).
  `format_arg` attributes let the compiler check printf arguments against
  the English msgid.
- `ciuki_intl_language()` (`CIUKI_LANG_EN` 0 / `CIUKI_LANG_IT` 1),
  `ciuki_intl_language_code()` ("en"/"it"), `ciuki_intl_posix_name()`
  ("en_US"/"it_IT"), `ciuki_intl_lcid()` (0x0409/0x0410),
  `ciuki_intl_set_language(code|NULL)`, `ciuki_intl_set_directory(dir|NULL)`
  (tests; also `$CIUKI_LOCALE_DIR`), `ciuki_intl_dos_country(&country, &page)`,
  `ciuki_intl_accel(label, out, size, &mark)`.
- Catalogs: `/System/Locale/<code>/LC_MESSAGES/<domain>.mo`, at most 1 MiB
  and 16384 entries each; a file that is missing, oversized, not MO
  revision 0 little-endian, out of bounds or not sorted is refused and the
  domain falls back to English. Loaded once per (language, domain), at most
  24 per process, kept for the life of the process; lookups are a binary
  search under a short spin lock.
- English never opens a file.

Pure model functions (`sdk/libciuki/intl_model.h`, no I/O): `cim_language`,
`cim_cfg_language`, `cim_cfg_store`, `cim_check`, `cim_find`, `cim_plural`,
`cim_form`, `cim_accel`. kernel32 and the Setup configuration writer use them.

## 4. Settings

- `desktop.cfg` line `ui_language=it|en` (unknown to `cfg_parse`, kept in
  `extra` and written back). The machine file `/system/settings/desktop.cfg`
  holds the machine default (Setup, `ciuki_language_setup.py`); a user's own
  `<profile>/Settings/desktop.cfg` holds the user's choice (Control Panel).
  An absent line means "no choice": the next level applies.
- Setup (`apps/setup/app.c` `st_language_choose`, `apps/control/configuration.c`):
  the chosen language also selects the formats, as Windows' Regional Settings
  do: Italian writes the `it_IT` defaults, English the `en_US` ones, replacing
  the image's own default (`config/desktop-defaults.cfg` has an English UI with
  `it_IT` formats; until fx-vmpolish an English installation kept that region
  and showed `3,60 GB`). Italian also preselects the Italian 142 keyboard and
  Europe/Rome while the user has not chosen them. Setup's own pages use the
  chosen language's decimal separator; HARDWARE.TXT stays English. After the
  installation every size follows Regional Settings (`ciuki/sizefmt.h`), not the
  interface language.

## 5. Plumbing

1. Native processes: `LC_MESSAGES` from the desktop (`apps/desktop/desktop.c`
   `launch_prepare`, `spawn_demo`), `LANG` unchanged (formats). Programs
   started outside a session (LOGON UI, services) resolve the machine default.
2. Desktop: resolves at first lookup in the session process; a new language
   applies at the next logon (a new session desktop).
3. Fonts: no change needed (section 1.4).
4. Win32 (`sdk/win32/kernel32/regional_io.h` `k32_ui_language`,
   `locale.c`, `modules.c`): the profile file is `%USERPROFILE%\Settings\desktop.cfg`
   (the kernel's `CIUKI_PROFILE_SETTINGS`), the machine file
   `C:\system\settings\desktop.cfg`; read once per process. `FindResourceA/W`
   pass the user UI language; `ntdll` `LdrFindResource_U` already tries
   `lang`, its primary language, neutral, 0x0409, English, any entry.
   Open for `setup-ext`: Wine code that calls `FindResourceExW(...,
   LANG_NEUTRAL)` directly still gets neutral/English (ntdll does not know
   the UI language); the fix belongs in ntdll's neutral order with a UI
   language published by kernel32, tested with the reused DLLs.
5. DOS VMs: `ciuki_intl_dos_country()`; the unified DOS kernel currently
   checks a single country-1/CP437 NLS package (`src/kernel/vm/dos_unified.c`
   `nls_tables`), so COUNTRY=039/CP850 needs the `setup-ext` lane's NLS
   package and FreeCOM Italian strings.
6. Image: `scripts/build_image.py` `l10n_payloads` compiles the checked
   catalogs into `/System/Locale` (deterministic, in `SFC_INCLUDE` and
   `scripts/make_update.py INCLUDE`); a broken catalog stops the build.

## 6. Developer how-to

### 6.1 Mark strings

In a `.c` file of a configured directory:

```c
#include "l10n.h"                         /* defines CIUKI_TEXT_DOMAIN, includes the runtime */

du_set_text(w, _("Cancel"));                                /* translated now */
static const char *const tabs[] = {N_("General"), N_("Advanced")};
label = _(tabs[i]);                                        /* translate a marked table at use */
item_text(m, C_("menu:start", "&Programs"), ...);          /* context = accelerator group */
snprintf(s, n, P_("%u file", "%u files", count), count);   /* plural */
snprintf(s, n, _("Volume: %d%%"), volume);                 /* format: keep every specifier */
```

Rules:

- Mark whole sentences; never build a sentence from translated fragments
  (word order differs). Use `%s`/`%u` with positional `%1$s` if Italian
  needs another order (the check allows reordering only with positions).
- `_()`, `C_()`, `P_()` only in `.c`/`.inc` files that include their own
  directory's `l10n.h`; headers shared between components use `N_()`/`NC_()`
  and the consumer translates (`D_("desktop", s)` for another domain's table).
- Contexts: an ambiguous word (`C_("toolbar", "Close")`) or an accelerator
  group: `menu:<name>` / `dialog:<name>`. Strings that replace one another in
  the same menu use a context without that prefix (example: the taskbar
  Undo items, context `taskbar undo`).
- Keep `...` (the check refuses a lost ellipsis), trailing newlines and
  every format specifier. `&&` is a literal ampersand.
- Program and product names stay as they are (CiukiOS, CiukNote, DOS Box,
  NetSurf); the tagline stays English.
- Kernel, boot, serial and log messages are not marked.
  - One exception has no catalog either: the display recovery screens (the
    VGA text step, the frame notice drawn into a held session's frame, and
    the bilingual orphan notice) are translated in
    `src/kernel/core/recovery_text.h`. A recovery never reads the disk and
    the kernel has no catalog or domain, so the English and Italian texts are
    compiled in there; `scripts/l10n.py` does not see them. Rules: Latin-1
    bytes only (never UTF-8), CP437-safe (section 9: lower-case accented
    vowels only, no À È Ì Ò Ù), at most 80 columns a line. The kernel picks
    the language from the desktop's `CIUKI_DISPLAY_LANGUAGE` report (the
    desktop sends `ciuki_intl_language()` at start and on change), else a held
    DOS session's own language (`CIUKI_DOSVM_BOOT_ITALIAN`), else English.
    `tests/host/console_latency_test.c` locks every VGA cell of the three
    texts. Their Italian terms follow the glossary (section 7) and the desktop
    catalog's "Display recovery" = "Ripristino dello schermo"
    (`apps/desktop/po/it.po`); change both together. A new language adds its
    text beside the others in that header, a `CIUKI_DISPLAY_LANGUAGE_*` value
    and its rows in that test.
- Not user text (a protocol keyword, a file name, a font face): leave it
  unmarked and, when the lint flags it, add `/* l10n-ignore */` on the line.
- Errors: show `ciuki_strerror(errno)` (Italian table when the UI language is
  Italian), never `strerror()`, in a window, dialog, notice or shell output;
  diagnostics on stderr and logs keep `strerror()`.
- Reports: the hardware report (`apps/hwreport`) translates its prose and
  labels; section tags (`[CPU]`) and register-level `key=value` records stay
  English so support tooling and developers read every report alike. The
  ScanDisk text is translated for the user (`scandisk_text()`), while
  `SCANDISK.LOG` and the kernel's startup report stay English.

### 6.2 Add or update a catalog

```sh
python3 scripts/l10n.py extract --domain <domain>   # creates/updates <dir>/po/it.po
$EDITOR <dir>/po/it.po                                # fill msgstr / msgstr[0..1]
python3 scripts/l10n.py check --domain <domain>      # must print "catalogs complete"
python3 scripts/l10n.py lint --area <area>           # unmarked English literals of the lane
                                                      # also &-labels ("&OK"), one-word labels passed to UI
                                                      # calls and format strings that carry a sentence
python3 scripts/l10n.py stats                        # progress per domain and area
```

`extract` keeps translations, adds new entries empty and removes unused ones
(printing them). PO references carry file names without line numbers, so
code edits do not churn the catalog. A new directory needs a
`config/l10n.json` entry (`sources`, `catalog`, `area`) and an `l10n.h`.

### 6.3 How the build checks

- `make build-full` runs `make l10n-check` (`scripts/l10n.py check`) first:
  it fails on a marked string without a translation, an unused or duplicate
  entry, a fuzzy entry, a changed plural, mismatched format specifiers, a
  lost or added accelerator (or one not on a letter, digit or `?`), a lost
  ellipsis or trailing newline, an access key used twice in one menu,
  dialog or page, in English or Italian (section 10), a wrong `Plural-Forms`/charset header, an
  `l10n.h` whose domain differs, a `.c` using `_()` without including
  `l10n.h`, or a header expanding `_()`.
- `make image` compiles the catalogs (`l10n_payloads`); the same check runs
  again and stops the image on any error.
- Host tests: `tests/host/l10n/` (runtime, tool, settings, Setup writer,
  Win32 wiring, font coverage, the pilot frames). Each lane adds Italian and
  English renders of its key screens and drives `lint --area <area> --max 0`.

### 6.4 Layout

Italian is often 20-40 % longer. Size controls for the Italian text (menus
size themselves; fixed dialogs must be checked in the lane's Italian
renders); never truncate. Fixed labels in `struct sh_item` are 44 bytes.
Widen a control only when its text differs from the English msgid, so the
English layout (and its goldens) stays pixel-identical (lane desktop:
`commdlg.c` Find/Replace and colour captions, `shell.c` `end_task_box`).

### 6.5 Headers, shared tables and keys (lane desktop)

- A desktop header translates with `#include "desk_tr.h"` and
  `DESK_TR(N_("..."))` (always the `desktop` domain); libdeskui's
  `power_refusal.h` names `libdeskui` explicitly.
- English data tables that are also identities (settings applets, launcher
  labels, schemes, layouts, appearance items, credit groups) stay plain
  English in their headers; their msgids are listed in
  `apps/desktop/l10n_shared.inc` and every program translates at use
  (`_(label)` in the desktop, `D_("desktop", label)` elsewhere). A literal
  `&` is `&&` in the msgid (`Taskbar && Start Menu`).
- Never compare a shown text with an English literal: compare with `_()` of
  the same msgid (or both). Dialog letter keys follow the translated label
  (`shell.c` `label_key()`), never fixed scan codes.
- Identities stay English (notification source names used for mutes,
  stored scheme names, profile folders); only their display is translated.

## 7. Glossary (Windows 98/XP Italian; mandatory for every lane)

**Checked against the Italian Windows 98 SE media on 2026-11-29 (lane `itterms`)**: the full table of terms with the
resource each comes from, the catalogue changes and the deliberate differences are in
`docs/design/localization-win98it-glossary.md`; the rows below were corrected to match it (the start button is
**Start**, the menu **menu Avvio**; the Start menu's Documents item is **Dati recenti**).

Style: commands and buttons in the imperative (Apri, Salva, Chiudi);
instructions in the infinitive ("Fare clic su Avanti"), impersonal errors
("Impossibile trovare il file"), no *Lei*/*tu*; sentence capitalization
("Pannello di controllo"); accents always (è, perché, più, Sì; capital È,
never E'); `...` kept; "CiukiDOS mode" is **modalità CiukiDOS**, never MS-DOS.

### 7.1 Shell, desktop and Start menu

| English | Italiano |
|---|---|
| Desktop | Desktop |
| My Computer / Computer | Risorse del computer |
| My Documents | Documenti |
| Documents (Start menu item: recent documents) | Dati recenti |
| Recycle Bin | Cestino |
| Network Neighborhood | Risorse di rete |
| Entire Network | Intera rete |
| Start (button) | Start |
| Start menu | menu Avvio |
| Taskbar | barra delle applicazioni |
| Taskbar & Start Menu | Barra delle applicazioni e menu Avvio |
| Quick Launch | Avvio veloce |
| Notification area (tray) | area di notifica |
| Programs | Programmi |
| Favorites | Preferiti |
| Settings | Impostazioni |
| Find | Trova |
| Files or Folders... | File o cartelle... |
| People... | Contatti... |
| On the Internet | In Internet |
| Help (Start menu) | Guida in linea |
| Help topics | Argomenti della Guida |
| Run... | Esegui... |
| Log Off <name>... | Disconnetti <nome>... |
| Shut Down... | Chiudi sessione... |
| Shut Down CiukiOS (dialog) | Chiudi sessione di CiukiOS |
| Shut down | Arresta il sistema |
| Restart | Riavvia il sistema |
| Restart in CiukiDOS mode | Riavvia in modalità CiukiDOS |
| Stand by | Standby |
| Hibernate | Sospensione |
| Lock | Blocca computer |
| About CiukiOS | Informazioni su CiukiOS |
| Keyboard Shortcuts | Tasti di scelta rapida |
| Accessories | Accessori |
| System Tools | Utilità di sistema |
| Entertainment | Svago |
| Communications | Comunicazioni |
| Games | Giochi |
| Developer | Sviluppo |
| (Empty) | (Vuoto) |
| Shortcut | collegamento |
| Create Shortcut | Crea collegamento |
| Toolbars | Barre degli strumenti |
| New Toolbar... | Nuova barra degli strumenti... |
| Address (toolbar) | Indirizzo |
| Links | Collegamenti |
| Arrange Icons | Disponi icone |
| Line Up Icons | Allinea icone |
| Auto Arrange | Disposizione automatica |
| Cascade Windows | Sovrapponi le finestre |
| Tile Windows Horizontally | Affianca le finestre orizzontalmente |
| Tile Windows Vertically | Affianca le finestre verticalmente |
| Minimize All Windows | Riduci a icona tutte le finestre |
| Undo Minimize All | Annulla Riduci tutto a icona |
| Wallpaper | Sfondo |
| Screen Saver | Screen saver |
| Task Manager | Gestione attività |
| End Task | Termina operazione |
| Not responding | Non risponde |
| Notifications | Notifiche |
| Welcome | Benvenuto |
| Log on / logon | Accedi / accesso |
| Empty Recycle Bin | Svuota Cestino |
| Restore (from the bin) | Ripristina |
| AutoPlay | Esecuzione automatica |

### 7.2 Windows, dialogs, buttons and common verbs

| English | Italiano |
|---|---|
| window | finestra |
| dialog box | finestra di dialogo |
| title bar | barra del titolo |
| menu bar | barra dei menu |
| toolbar | barra degli strumenti |
| status bar | barra di stato |
| scroll bar | barra di scorrimento |
| tab | scheda |
| button | pulsante |
| check box | casella di controllo |
| option button | pulsante di opzione |
| list box | casella di riepilogo |
| drop-down list | casella di riepilogo a discesa |
| text box | casella di testo |
| wizard | procedura guidata |
| Minimize | Riduci a icona |
| Maximize | Ingrandisci |
| Restore | Ripristina |
| Move | Sposta |
| Size | Ridimensiona |
| Close | Chiudi |
| Always on Top | Sempre in primo piano |
| Full screen | Schermo intero |
| OK | OK |
| Cancel | Annulla |
| Apply | Applica |
| Yes / No | Sì / No |
| Yes to All | Sì a tutti |
| Browse... | Sfoglia... |
| < Back / Next > | < Indietro / Avanti > |
| Finish | Fine |
| Retry / Ignore / Abort | Riprova / Ignora / Interrompi |
| Continue | Continua |
| Skip | Salta |
| Open | Apri |
| Open With | Apri con |
| Save / Save As | Salva / Salva con nome |
| Print / Print Preview | Stampa / Anteprima di stampa |
| Page Setup | Imposta pagina |
| Exit | Esci |
| Undo / Redo | Annulla / Ripeti |
| Cut / Copy / Paste | Taglia / Copia / Incolla |
| Paste Shortcut | Incolla collegamento |
| Delete | Elimina |
| Rename | Rinomina |
| Select All | Seleziona tutto |
| Find Next | Trova successivo |
| Replace | Sostituisci |
| Go To | Vai a |
| Refresh | Aggiorna |
| Properties | Proprietà |
| Explore | Esplora |
| Send To | Invia a |
| Quick View | Anteprima |
| File (menu) | File |
| Edit (menu) | Modifica |
| View (menu) | Visualizza |
| Insert | Inserisci |
| Format | Formato |
| Tools | Strumenti |
| Help (menu bar) | ? |
| Options | Opzioni |
| General / Advanced | Generale / Avanzate |
| Default | Predefinito |
| Custom | Personalizzato |
| Details / List | Dettagli / Elenco |
| Large Icons / Small Icons | Icone grandi / Icone piccole |
| Sort by / Arrange by | Ordina per / Disponi per |
| By Name / Type / Size / Date | Per nome / tipo / dimensione / data |
| Install / Uninstall | Installa / Disinstalla |
| Add / Remove | Aggiungi / Rimuovi |
| Change | Cambia |
| Enable / Disable | Attiva / Disattiva |
| Start / Stop (a service) | Avvia / Arresta |
| Download / Upload | Scarica / Carica |
| Connect / Disconnect | Connetti / Disconnetti |
| Search | Cerca |
| Update (verb) | Aggiorna |

### 7.3 Files and disks

| English | Italiano |
|---|---|
| file | file (m.) |
| folder | cartella |
| drive | unità |
| hard disk | disco rigido |
| 3½ Floppy (A:) | Floppy da 3,5" (A:) |
| CD-ROM drive | unità CD-ROM |
| Removable Disk | Disco rimovibile |
| path | percorso |
| File name / File type | Nome file / Tipo file |
| Size | Dimensione |
| Modified (details column) | Modificato |
| Last modified (properties) | Ultima modifica |
| Attributes | Attributi |
| Read-only / Hidden / Archive / System | Sola lettura / Nascosto / Archivio / Sistema |
| Free space / Used space / Capacity | Spazio disponibile / Spazio utilizzato / Capacità |
| bytes | byte |
| %u object(s) | %u oggetto / %u oggetti |
| %u file(s) | %u file |
| %u folder(s) | %u cartella / %u cartelle |
| Text Document | Documento di testo |
| Bitmap Image | Immagine bitmap |
| Format (disk) | Formatta |
| Copy Disk | Copia disco |
| Compress / Extract | Comprimi / Estrai |
| Confirm File Delete | Conferma eliminazione file |
| Confirm File Replace | Conferma sostituzione file |
| Move to the Recycle Bin? | Spostare ... nel Cestino? |

### 7.4 Control Panel and system

| English | Italiano |
|---|---|
| Control Panel | Pannello di controllo |
| Add/Remove Programs | Installazione applicazioni |
| Add New Hardware | Installazione nuovo hardware |
| Accessibility Options | Accesso facilitato |
| Date/Time | Data e ora |
| Time zone | Fuso orario |
| Daylight saving time | ora legale |
| Display | Schermo |
| Screen area / resolution | Area dello schermo / risoluzione |
| Colors | Colori |
| Refresh rate | Frequenza di aggiornamento |
| Appearance | Aspetto |
| Fonts (folder) | Tipi di carattere |
| Font (typeface in a dialog) | Tipo di carattere |
| Keyboard | Tastiera |
| Keyboard layout | Layout di tastiera |
| Mouse / pointer | Mouse / puntatore |
| Double-click speed | Velocità doppio clic |
| Regional Settings | Impostazioni internazionali |
| Display language | Lingua dell'interfaccia |
| Sounds | Suoni |
| Multimedia | Multimedia |
| Volume Control | Controllo volume |
| Mute | Disattiva audio |
| Game Controllers | Periferiche di gioco |
| Modems | Modem |
| Passwords | Password |
| Power Management | Risparmio energia |
| Power schemes | Combinazioni risparmio energia |
| Users / User Accounts | Utenti / Account utente |
| System Properties | Proprietà del sistema |
| Device Manager | Gestione periferiche |
| device | periferica (never "dispositivo") |
| driver | driver |
| Hardware Profiles | Profili hardware |
| Performance | Prestazioni |
| Resources / IRQ | Risorse / Richiesta di interrupt (IRQ) |
| This device is working properly. | La periferica funziona correttamente. |
| Port (COM & LPT) | Porta (COM e LPT) |
| Internet Options | Opzioni Internet |
| ScanDisk | ScanDisk |
| Disk Defragmenter | Utilità di deframmentazione dischi |
| Disk Cleanup | Pulitura disco |
| Disk Management | Gestione disco |
| Scheduled Tasks | Operazioni pianificate |
| System Information | Informazioni di sistema |
| Resource Meter | Misuratore risorse |
| System Configuration Utility | Utilità di configurazione di sistema |
| Registry / Registry Editor | Registro di configurazione / Editor del Registro di configurazione |
| System File Checker | Controllo file di sistema |
| Backup | Backup |
| CiukiDOS Prompt | Prompt di CiukiDOS |
| CiukiDOS mode | modalità CiukiDOS |
| Command prompt | Prompt dei comandi |

### 7.5 Accessories and applications

| English | Italiano |
|---|---|
| Notepad (generic) | Blocco note |
| Calculator | Calcolatrice |
| Character Map | Mappa caratteri |
| Clipboard / Clipboard Viewer | Appunti / Visualizzatore Appunti |
| Media Player | Lettore multimediale |
| CD Player | Lettore CD |
| Sound Recorder | Registratore di suoni |
| Image Viewer | Visualizzatore immagini |
| Magnifier | Magnifier (Windows 98 keeps the English name; Paint's tool stays "Lente di ingrandimento") |
| Clock | Orologio |
| Phone Dialer | Connessione telefonica |
| Briefcase | Sincronia file |
| Help Topics | Argomenti della Guida |

### 7.6 Network

| English | Italiano |
|---|---|
| Network | Rete |
| Workgroup | Gruppo di lavoro |
| Computer name | Nome computer |
| Sharing / Share | Condivisione / Condividi |
| Shared folder | Cartella condivisa |
| Map Network Drive | Connetti unità di rete |
| Disconnect Network Drive | Disconnetti unità di rete |
| Network adapter | Scheda di rete |
| Dial-Up Networking | Accesso remoto |
| Connection | Connessione |
| IP address / Subnet mask / Gateway | Indirizzo IP / Subnet mask / Gateway |
| DNS server | Server DNS |
| Obtain an IP address automatically | Ottieni automaticamente un indirizzo IP |
| Network cable unplugged | Cavo di rete scollegato |
| Connected / Disconnected | Connesso / Disconnesso |

### 7.7 Printing

| English | Italiano |
|---|---|
| Printer / Printers | Stampante / Stampanti |
| Add Printer | Aggiungi stampante |
| Default printer | Stampante predefinita |
| Set as Default | Imposta come predefinita |
| Print queue | Coda di stampa |
| Pause Printing | Interrompi stampa |
| Purge Print Documents | Elimina documenti in stampa |
| Paper size | Formato carta |
| Orientation / Portrait / Landscape | Orientamento / Verticale / Orizzontale |
| Copies | Copie |
| Page range / All / Pages | Intervallo pagine / Tutte / Pagine |
| Print to file | Stampa su file |
| Margins | Margini |

### 7.8 Power

| English | Italiano |
|---|---|
| Battery | Batteria |
| Power Meter | Misuratore alimentazione |
| Plugged in | Alimentazione da rete elettrica |
| Running on batteries | Alimentazione a batterie |
| Turn off monitor | Spegni il monitor |
| Turn off hard disks | Disattiva i dischi rigidi |
| It's now safe to turn off your computer. | È ora possibile spegnere il computer. |

### 7.9 Accounts and security

| English | Italiano |
|---|---|
| Administrator | Amministratore |
| Standard user | Utente standard |
| Guest | Guest |
| User name | Nome utente |
| Password | Password |
| Change Password | Cambia password |
| Old / New / Confirm new password | Vecchia password / Nuova password / Conferma nuova password |
| Log On to CiukiOS | Accesso a CiukiOS |
| Access denied | Accesso negato |
| Permissions | Autorizzazioni |
| Profile | Profilo |

### 7.10 Messages and errors

| English | Italiano |
|---|---|
| Error / Warning / Information | Errore / Avviso / Informazioni |
| Cannot find the file | Impossibile trovare il file |
| The disk is full. | Il disco è pieno. |
| Not enough memory | Memoria insufficiente |
| This program has performed an illegal operation and will be shut down. | Il programma ha eseguito un'operazione non valida e verrà chiuso. |
| Please wait... | Attendere... |
| Loading... / Saving... / Copying... | Caricamento in corso... / Salvataggio in corso... / Copia in corso... |
| Completed | Completato |
| Failed | Operazione non riuscita |
| Unknown | Sconosciuto |
| None | Nessuno |
| Not available | Non disponibile |
| Invalid | Non valido |
| Are you sure you want to delete X? | Eliminare X? |
| Click OK to continue. | Fare clic su OK per continuare. |
| Type the name of a program... | Digitare il nome del programma... |

## 9. DOS code page (lead decision, 2026-11-09)

Italian DOS VMs report **country 039 with code page 437**, not 850
(`docs/validation/fx-l10n-ext.md` S9/S10). CP437 already holds every
lower-case Italian accented letter: à 85h, è 8Ah, é 82h, ì 8Dh, ò 95h,
ù 97h, and É 90h. It has **no** À, È, Ì, Ò, Ù (CP850 puts them at B7h, D4h,
DEh, E3h, EBh, where CP437 has box-drawing characters ╖ ╘ ▐ π δ). Code page 850
would replace the box-drawing characters DOS games and text-mode programs draw
with, and would need a VMM NLS change (DOS-window font, short-name mapping,
the bind's NLS invariant). FreeDOS ships exactly this pairing as its
COUNTRY.SYS entry `it_437`.

Rule for DOS-side Italian text: use only characters that exist in CP437. Write
an upper-case accented vowel as the plain capital with an apostrophe, as
Italian DOS programs of the time did ("E' possibile"), or rephrase so the
accent falls on a lower-case letter. Checked: FreeCOM 0.85a
`strings/italian.lng` uses only 82h, 85h, 8Ah, 8Dh, 95h, 97h, and `italian.err`
only 85h; the pinned `CMD-IT.COM` therefore renders correctly in CP437.

## 8. Pilot

The desktop Start menu (top level, Find, Settings, Documents, Help,
Programs groups), the taskbar menu, the Toolbars and toolbar menus, the
power menu, the Start button ("Start", fx-itterms; it read "Avvio" before) and the tray tooltips are marked
(`apps/desktop/shell.c`) and translated (`apps/desktop/po/it.po`, 71
strings); the Control Panel's Display language strings are in
`apps/control/po/it.po`. `tests/host/l10n/test_pilot.py` renders the
production shell at 1024x768 in English and Italian; English is
pixel-identical with no catalog, an English language or `LC_ALL=C`.
Review copies: `build/codex/fx-l10n/infra/`.

## 10. Access keys unique per menu, dialog and page (fx-rtfm round 2, 2026-11-22)

Rule. Microsoft's Windows UX guidelines, "Keyboard"
(<https://learn.microsoft.com/en-us/windows/win32/uxguide/inter-keyboard>):
"Assign unique access keys within a menu level" and, for dialog boxes,
"Whenever possible, assign unique access keys to all interactive controls or
their labels"; when an access key is not unique, pressing it only moves the
focus instead of choosing the item. CiukiOS applies the rule to every menu,
dialog and property page, in the English source strings and in every
catalogue. The finding that started it: the Recycle Bin's File menu had
`R&estore` and `&Empty Recycle Bin` (both E in English; Windows 98 puts
Empty on B).

`scripts/l10n.py check` (also run by `make l10n-check` and the image build)
fails with `access key '<k>' twice in <group> (English|Italian): [...]`.
Groups (`access_key_groups`):

1. a catalogue context `menu:<x>`, `dialog:<x>` or `page:<x>` (D11): one menu,
   dialog or property page;
2. menus built in code: a `struct du_menu`/`struct du_menu_item` array
   initializer (one array, one menu); the elements one function assigns to
   one array as `(struct du_menu_item){...}`/`(struct du_menu){...}`; and the
   calls of a file's builder function, listed in `config/l10n.json`
   `access_key_builders` (Files `popup_add`, Control Panel `pw_menu_item`,
   NetSurf `add`), between two `du_popup()`, `return` or `else`. The labels
   of one element (a ternary such as Pause/Resume) are alternatives and are
   not compared with each other.

Items of one group that a program never shows together are listed in
`config/l10n.json` `access_key_exclusive` with the condition that separates
them; an entry that excuses no duplicate fails the check, so the list cannot
go stale. Five entries: Files' item popup (Format only on a USB/floppy drive
item vs Open Containing Folder only in Find results; Italian u of AutoPlay on
a drive item vs Play in Music Player below a drive root; Italian o of Open
With on a file vs Drive Converter on a drive item) and the libprint
`dialog:page setup` context, which serves two dialogs and the pages of one
sheet (Port on the Details page vs Portrait on the Paper page; Name only in
the printer Properties vs Printer... only in Page Setup).

Choice of the new key, in order: the key of the Windows 98 resource of the
same name; otherwise Wine's resource of the same program as a proxy (Wine
`dlls/comdlg32/comdlg32.rc` Page Setup `L&eft:`/`T&op:`,
`programs/wordpad/wordpad.rc`; ReactOS
`base/applications/mspaint/lang/en-US.rc` `C&opy to...`; all at tag
`wine-10.0` / ReactOS master); otherwise the first free letter of the most
distinctive word. Translations keep their wording; an Italian key moves to a
free letter of the same text, and the text changes only where no letter of it
is free (Open Containing Folder: `Apri cartella di ori&gine`). Sources:
<https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/comdlg32/comdlg32.rc>,
<https://github.com/wine-mirror/wine/blob/wine-10.0/programs/wordpad/wordpad.rc>,
<https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/shell32/shell32.rc>,
<https://github.com/reactos/reactos/blob/master/base/applications/mspaint/lang/en-US.rc>.

Out of scope of the lint (recorded, not checked): dialogs and pages built
with plain `_()` labels outside a `dialog:`/`page:` context (System
Configuration, Accessibility Options, the dial-up objects and the mail
account dialog had candidate duplicates when their builder calls were
grouped per function; a function there often builds several tabs, so the
grouping needs per-dialog contexts first), and labels chosen at run time
(Files' type verbs read from the registry; Safely Remove/Eject and the
Italian `&Espelli disco`/`&Elimina` collision are fixed and checked since
round 4, section 10.2).


### 10.1 Round 3: the round-2 keys checked against Wine and ReactOS (fx-rtfm, 2026-11-22)

Every label whose access key round 2 chose was looked up in Wine 10.0 (`dlls/shell32/shell32.rc`,
`programs/winefile/winefile.rc`, `programs/explorer/explorer.rc`, `programs/wordpad/wordpad.rc`,
`dlls/comdlg32/comdlg32.rc`, read from the pinned tree in `build/external/wine-10.0`), in ReactOS master
(`dll/win32/shell32/lang/en-US.rc` and `it-IT.rc`, `base/applications/mspaint/lang/en-US.rc`,
`base/applications/mplay32/lang/en-US.rc`, read verbatim from raw.githubusercontent.com) and in the Windows 98
Resource Kit text (`build/rskt`: its menus are named in prose, the only underlined keys it shows are `<u>F</u>ormat`
and `<u>F</u>ont`, so it settles none of these). Wine's shell32 has no Send To, Copy Disk, Empty Recycle Bin or Set as
Default item at all.

| Label (CiukiOS) | Reference found | Result |
| --- | --- | --- |
| Files item popup `Se&nd To...` | ReactOS `IDS_SENDTO_MENU "Se&nd To"` (en-US and it-IT) | matches |
| Files File menu `Send &To...` | ReactOS `"Se&nd To"`; ReactOS `FCIDM_SHVIEW_NEW "Ne&w"` | **corrected** to `Se&nd To...` and `Ne&w` (was `&New`); `Open &With...` then shared W and became `Open W&ith...` (ReactOS `IDS_OPEN_WITH "Open With"` has no key: first free letter of the distinctive word). Italian texts unchanged; the area self-test's `fm.new_items` presses `Ne&w` |
| `Empty Recycle &Bin` | ReactOS `IDS_EMPTY_BITBUCKET "Empty Recycle Bin"` (no key); Wine: absent | unverified, kept |
| `Cop&y Disk...` | Wine, ReactOS: absent | unverified, kept |
| `Set as De&fault` (Printers) | Wine, ReactOS shell32: absent (only `&Set Default` of the file-type dialog); ReactOS printui: no such file | unverified, kept |
| `R&estore` (Recycle Bin) | Wine `"#msgctxt#recycle bin#&Restore"`, ReactOS `IDS_RESTORE "Restore"` | differs from Wine, kept: Wine's menu has no Properties, CiukiOS's has `P&roperties` (R) in the same menu |
| View `Lar&ge Icons`, `S&mall Icons`, `&List`, `&Details`, `Arrange &Icons`, `by &Name`/`&Type`/`&Size`/`&Date`, `&Auto Arrange` | Wine shell32 view menus (and ReactOS) | match |
| `Lin&e Up Icons` | Wine `"Line up Icons"` (no key); ReactOS: `Align to &Grid` only | unverified, kept |
| `Paste &Shortcut` | ReactOS `"Paste &shortcut"` | matches |
| Page Setup `Le&ft:`, `&Top:` | Wine `L&eft:`, `T&op:` with `&Size:`, `&Tray:`, `&Portrait`, `&Landscape`, `P&rinter...` | differ, kept: CiukiOS's labels are `Paper &size:`, `Sourc&e:` (E taken), `Pri&nter...`; Wine moved Top to O only because of `&Tray:`, which CiukiOS does not have |
| WordPad Options `R&uler` | Wine `&Ruler`, with wrap options `&No line wrapping`, `Wrap text by the &window border`, `Wrap text by the &margin` | differs, kept: CiukiOS keeps the Windows wording `Wrap to &ruler`, which holds R |
| WordPad popup `Pa&ragraph...` | Wine `&Paragraph...` beside `&Paste` (Wine's own popup repeats P) | differs, kept (the lint forbids the repeat) |
| Paint `C&opy To...` | ReactOS `"C&opy to..."` | matches |
| Paint `C&ustom Zoom...` | ReactOS: `&User defined` submenu, no Custom item | unverified, kept |
| Media Player `T&racks` | ReactOS mplay32: no Tracks menu | unverified, kept |
| Image Viewer, Phone Dialer, Serial terminal, Scheduled Tasks, IDE, Mail, Music, Power Schemes, Files' disk tools (`Disk C&leanup...`, `Disk Defra&gmenter...`, `Bac&kup / Restore...`, `Dri&ve Converter...`), `File T&ypes...`, `Thumb&nails`, `New Sh&ortcut...`, `New Do&cument...`, `&AutoPlay`, `Play in M&usic Player`, `Safely r&emove`, `C&ontrol Panel` | no Wine or ReactOS resource of the same program and item | unverified, kept |

Correcting the unverified keys needs the Windows 98 resources themselves (a resource dump of the owner's Windows 98
`shell32.dll`, `explorer.exe` and the accessories), which this tree does not have.

### 10.2 Round 4: Open With and runtime-replaced labels (fx-rtfm, 2026-11-22)

- Files' File menu: `Open W&ith...` became `Open Wit&h...`, the Windows XP English key (lead decision), after checking
  that H is free in that menu (English: O, H, W, D, M, R, E, C, S, N, B, F). The item popup keeps `Open &With...`
  (it has `S&haring...`). Italian keeps `Apri c&on...` in both: no Italian source for the Windows key was found
  (ReactOS it-IT `IDS_OPEN_WITH "Apri con"` has none), and O is free in the Italian File menu once the item below
  is fixed.
- The File menu's Safely Remove/Eject item is relabelled at run time by `removal_label()`, which used the popup's
  context `files removal`, so the lint never compared it with the File menu: in Italian `Rimuovi in m&odo sicuro`
  collided with `Apri c&on...` and `&Espelli disco` with `&Elimina`. The caller now passes the labels in the context of
  the menu that shows them: the File menu's are `menu:files-file` entries (`Rimuovi in &modo sicuro ...`,
  `Espelli &disco ...`); the popup's appear inside its `popup_add()` call, so the builder group sees them, and the
  Italian popup Eject became `Espelli &disco ...` (D shared only with `Copia &disco...`, floppy drives only). The
  mutually exclusive pairs are recorded in `config/l10n.json` `access_key_exclusive` with their reasons.
- New label: the item popup's default item of a registration file is `Mer&ge` (Windows 98's regfile verb;
  Italian `&Unisci`, unverified against an Italian Windows resource), exclusive with the drive-only items that share
  G/U.

## 11. Windows 98 Italian program names (fx-itnames)

Directive `docs/directives/fx-itnames.md` (2026-12-17). An audit of ciukios.com proposed eight renames. Each was checked
against the **Italian Windows 98 SE installation media** supplied by the owner (`third_party/mswin98se/Win98SE.iso`,
ignored, never committed). Method: the CABs of `win98/` were extracted and the `[Strings]` sections of the Setup INFs,
the string tables of `rsrcmtr.exe`, `regedit.exe`, `msconfig.exe`, and the Help (`windows.chm`, `dialer.chm`) were read.
Only terms are recorded here. The Microsoft Language Portal is an interactive search page with no stable per-term URL
and the media are the stronger primary source, so it was not used. One secondary source agrees on Briefcase: the
Camera di Commercio di Pavia's Windows 98 course (<https://www.pv.camcom.gov.it/files/Intranet/Materiale_didattico/Area_informatica/Corso_Windows_98.doc>)
and 01net (<https://www.01net.it/sincronizzare-il-notebook-con-il-desktop/>: File > Nuovo > Sincronia file).

| English (CiukiOS) | Audit's proposal | Windows 98 SE Italian (source) | Result |
| --- | --- | --- | --- |
| Resource Meter | Indicatore risorse | **Misuratore risorse**: `appletpp.inf` `SysMeter_Desc`, `SYSMETEROpt_DESC` "Misuratore risorse di sistema"; `rsrcmtr.exe` window title and text. "Indicatore risorse" occurs nowhere. | kept |
| Quick View | Visualizzazione rapida | **Anteprima**: `appletpp.inf` `FV_DESC`, `QVplus_DESC`; `windows.chm` "in anteprima". "Visualizzazione rapida" occurs nowhere; it is only a search keyword in CiukiOS. | kept (round 2: the Quick View help text still named the command "Visualizzazione rapida"; fixed, see below) |
| Briefcase | Valigetta | **Sincronia file**: `net.inf` `Briefcase_Desc`, `FS_Desc`, `CreateBrief_Desc` "Crea Sincronia file"; `windows.chm` (8 topics). "Valigetta" occurs nowhere in the media. | kept |
| Phone Dialer | Composizione numeri | **Connessione telefonica**: `appletpp.inf` `DIALER_DESC`, `DialerOpt_DESC`; `dialer.chm`. "Composizione numeri" occurs nowhere. | kept |
| Dial-Up Networking | Accesso remoto | **Accesso remoto**: `rna.inf` `Remote_Desc`, `PUI_DESC_RNA`. | kept (already used everywhere) |
| Mail and News | Posta e notizie | No Italian name: the media show **Outlook Express** (`oe9x50.inf` `OUTLOOK`) and keep "Mail and News" in English ("Leggimi (Mail and News)", `STR_MN_README`); the old IE4 names were "Posta elettronica" and "News" (`STR_MAIL_OLD`, `STR_NEWS_OLD`). "Posta e notizie" and "Posta e news" occur nowhere. | no reliable name: kept **Posta e news** (Start menu, window title, help and About all agree) |
| Registry Editor | Editor del Registro di sistema | **Editor del Registro di configurazione**: `regedit.exe` window title, About, status texts; `msinfo.inf` "Controllo del Registro". "Registro di sistema" does not appear in `regedit.exe`. | kept |
| Log Viewer | Visualizzatore registri | no Windows 98 program (CiukiOS's own); the audit's single name was adopted | **changed**: window title, About menu and About text now read Visualizzatore registri, as the Start menu already did (was "Visualizzatore log") |

Other differences found by comparing every Start menu, Accessories and System Tools name with the INF `[Strings]`:

| English (CiukiOS) | Was | Now | Source |
| --- | --- | --- | --- |
| System Configuration (Start menu, About, notices, terminal help) | Configurazione di sistema (the window title and menu already read Utilità di configurazione di sistema) | **Utilità di configurazione di sistema** everywhere | `msconfig.exe` window title and About command |
| CiukiOS Update ("Update program" text, rolled-back balloon) | Aggiornamenti di CiukiOS / Aggiornamento di CiukiOS annullato | **CiukiOS Update** (the program name stays English, as Italian Windows 98 kept "Windows Update") | owner decision; Start menu, Control Panel, title and help already read CiukiOS Update |

Every other program label (Calcolatrice, Mappa caratteri, Lettore CD, Registratore di suoni, Controllo volume, Lettore
multimediale, Campo minato, Solitario, Connessione diretta via cavo, Visualizzatore Appunti, Monitor di sistema,
Operazioni pianificate, Stampanti, Pannello di controllo, Esplora risorse, Utilità di sistema, Svago, Giochi,
Comunicazioni) matches the INF string of the same program. CiukiOS-only programs (Disk Management, Hardware Report,
Image Viewer, Task Manager, Welcome, Terminal, Music Player and the like) have no Windows 98 name and keep theirs.

**Edition names.** User-visible Italian text calls the games edition "edizione Giochi" (`scripts/make_update.py`
`for_it`); file names (`...-games-disk.zip`) and English text ("Games edition") do not change.

**Setup stop page.** The "Everything else" line of `apps/setup/pages.c` is built from translatable pieces with the
msgctxt "hardware categories that passed": one passed category has its own sentence (gender and number agree), several
share "%s are supported." with the list joined by commas and a translatable last conjunction. Italian reads
"Firmware, disco rigido, CD-ROM, scheda video e dispositivi di input sono supportati." The input category is
"dispositivi di input" (masculine) rather than the glossary's "periferiche di input" so that every list of two or more
agrees ("supportati") whichever categories passed: display and input are the only feminine candidates and
"periferiche di input" would make a list of only those two ungrammatical. Frames: `it-hardware-refusal-1..4`
(`tests/host/setup/goldens.json`); text rows: `setupui_test.h`.

**Round 2 (2026-12-17, review r1 follow-ups).**

- *Quick View help.* The Anteprima help topic (`apps/accessories/po/it.po`) told the user to choose "Visualizzazione
  rapida" from the context menu; the command is "Anteprima" (as the Windows 98 SE media show), so the claim above that
  the catalogues read Anteprima everywhere was wrong for that sentence. Fixed. "Visualizzazione rapida" now remains only
  as a search keyword of the topic.
- *Automatic Skip Driver.* One Italian name everywhere: **Agente di esclusione automatica**, the Windows 98 SE value of
  `ASD_NAME` in `msinfo.inf` (`win98/PRECOPY2.CAB`, line `ASD_NAME = "Agente di esclusione automatica"`, re-read from the
  media in round 2). Replaces "Salto automatico driver" (System Configuration tab, help, About) and "Esclusione automatica
  driver" (notices of the desktop). The accessories texts that said "l'agente Salto automatico driver" now read "l'Agente
  di esclusione automatica" because the name already contains the noun.
- *Games edition shortcuts.* `scripts/build_games_edition.py` writes the English byte string "<title> (Games edition)"
  into each installed shortcut, which cannot depend on the user's language. The desktop now translates that exact trailing
  suffix when it draws the Start menu (`shortcut_menu_label` in `apps/desktop/shell_g18.h`, also used by the Programs list
  window): msgid "(Games edition)" in the desktop domain, Italian "(edizione Giochi)". The title is untouched; English
  output is the stored label byte for byte; the on-disk shortcut and its removal token do not change.
- *Smaller fixes.* "CiukiOS Update: aggiornamento annullato" (rolled-back balloon title, 39 bytes of a 64-byte title);
  the System Configuration About text reads "Utilità di configurazione di sistema di CiukiOS - ..." like the other About
  texts; the Setup hardware row "Display" reads **Scheda video** (the Windows 98 Device Manager term), matching the stop
  page; the Briefcase help names its commands "Nuova Sincronia file" and "Apri Sincronia file" as the menus do.
