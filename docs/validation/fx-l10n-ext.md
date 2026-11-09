# fx-l10n lane 5 (setup-ext): NetSurf, Win32 and CiukiDOS in Italian

Directive `docs/directives/fx-l10n.md` (owner decision 2026-11-09), lane
`setup-ext`, worktree `wt/fx-l10n-ext`. Written 2026-11-09. The lane builds
on the `infra` lane's runtime (`<ciuki/intl.h>`, `scripts/l10n.py`,
`config/l10n.json`, the glossary of `docs/design/localization.md` section 7)
and is merged after it.

## Sources

- NetSurf 3.11 (pinned archive `config/netsurf.json`): `resources/FatMessages`
  carries 542 `it.all`/`it.fb` messages for the framebuffer filter against 551
  English ones (missing: `NetSurf`, the six binary size units, `BadURL`,
  `FetchFailedToFinish`); `resources/it/{welcome,credits,licence}.html`;
  `Makefile` `MESSAGES_LANGUAGES` and `Makefile.macros` `split_messages`
  build `<frontend>/res/<lang>/Messages`; `frontends/framebuffer/findfile.c`
  `get_language_env()` reads `LANGUAGE`, `LC_ALL`, `LC_MESSAGES`, `LANG` and
  `fb_init_resource_path()` searches `<respath>/<lang>` before `<respath>`;
  `utils/messages.h` `messages_get_buff()` formats a Messages entry.
  <https://source.netsurf-browser.org/netsurf.git/tree/frontends/framebuffer/findfile.c?h=release/3.11>
- Wine 10.0 `dlls/ntdll/resource.c` `find_entry()`: language order requested,
  primary/`SUBLANG_NEUTRAL`, neutral, and for a `LANG_NEUTRAL` request the
  thread locale, the user language and its neutral sublanguage (unless
  `SUBLANG_SYS_DEFAULT`), the system language and its neutral sublanguage,
  US English, then the first entry.
  <https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/ntdll/resource.c>
- Microsoft: `FindResourceEx` (`LANG_NEUTRAL` uses the thread's/UI language),
  `FormatMessage` `dwLanguageId` (0: neutral, thread, user default, system
  default, US English; a named language not found gives
  `ERROR_RESOURCE_LANG_NOT_FOUND`), `MessageBoxEx` `wLanguageId` (the language
  of the predefined buttons), `NtQueryDefaultUILanguage`/`NtQueryInstallUILanguage`.
  <https://learn.microsoft.com/windows/win32/api/winbase/nf-winbase-findresourceexw>,
  <https://learn.microsoft.com/windows/win32/api/winbase/nf-winbase-formatmessage>,
  <https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-messageboxexa>
- Wine `po/it.po` (user32 strings) as a cross-check of Microsoft Italian
  terms; where it differs from the glossary the glossary wins (`Interrompi`,
  not `Abbandona`; `Elimina`, not `Cancella`).
- FreeDOS 1.3 `freecom.zip` (pinned in `third_party/freedos/1.3/UPSTREAM.json`,
  package SHA-256 25fef030...): `BIN/COMMAND.COM` is byte-identical to
  `BIN/FREECOM/XSWAP/CMD-EN.COM`; `BIN/FREECOM/XSWAP/CMD-IT.COM` (88,577
  bytes, SHA-256 940caa2c...) is FreeCOM 0.85a's official Italian build
  ("Comando o nome di file non valido"). FreeCOM takes its first argument as
  its own directory (COMSPEC).
- FreeDOS kernel 2043 `kernel/country.asm` (pinned source): `it_437 cnf
  39,437,DMY,"E","U","R",0,0,".",",","/",".",0,2,_24`; `kernel/config.c`
  `LoadCountryInfo()`/`LoadCountryInfoHardCoded()`. RBIL INT 21h AH=38h
  (34-byte country information: date format, currency, separators, currency
  format, digits, time format, case map, data-list separator), AH=65h
  (extended country information), 6523h (yes/no character).
- Windows 98 Resource Kit appendix A (`build/rskt/wrkappa_*.htm`): Setup's
  regional choice sets the MS-DOS country and code page.

## Decisions

| # | Decision | Why |
|---|---|---|
| S1 | NetSurf core text: upstream's Italian `Messages` (split from FatMessages by the upstream tool, `MESSAGES_LANGUAGES := en it`) in `/system/netsurf/it/`, plus `port/messages_ciuki_it.txt` for the CiukiOS keys and the nine keys upstream leaves untranslated | upstream translation, upstream loader; `build.py` `check_language()` fails the build when a key of the English file is missing or a CiukiOS key changes its conversions |
| S2 | Language selection: `chrome.c` sets `LANGUAGE` to `ciuki_intl_language_code()` unless set; NetSurf's own `findfile.c` then picks `it/Messages` and the Italian about: pages | `LANG` is the regional format in CiukiOS (localization.md D5); no NetSurf core change |
| S3 | CiukiOS's own chrome, download and fetch messages: gettext domain `netsurf` (`sdk/netsurf/port/l10n.h`, `sdk/netsurf/po/it.po`, 158 strings) | the infra catalog checks (specifiers, accelerators, ellipses) apply; the strings are display-only (no serial log carries them) |
| S4 | Sentences CiukiOS patches wrote into NetSurf core in English (file/resource 404 body, document/layout admission, profile warning): patch `0028-fx-l10n-messages.patch`, Messages keys `Ciuki*` | core files cannot use the frontend catalog; the stderr line `NetSurf error page: ...` keeps the English `docmem.inc` text (logs stay English) |
| S5 | ntdll `LANG_NEUTRAL` lookups follow Wine's order with the UI languages instead of the thread locale; kernel32 publishes the user/system UI languages once (`w32_set_ui_languages`), ntdll also exports `NtQueryDefaultUILanguage`/`NtQueryInstallUILanguage` | Wine's Italian resources (0x0010) load for `FindResourceExW(...,LANG_NEUTRAL)` too; CiukiOS's thread locale is the format, not the UI language |
| S6 | kernel32 `FormatMessage` system table in Italian for the Italian UI language (0, `LANG_USER_DEFAULT`, `LANG_SYSTEM_DEFAULT`) and `LANG_ITALIAN`; other languages still `ERROR_RESOURCE_LANG_NOT_FOUND` | Windows semantics; Windows Italian wording |
| S7 | USER (MessageBox buttons and default caption, property sheet and wizard buttons, MDI "Select Window"), MPR (Map/Disconnect Network Drive), GDI32 printer properties and shell file-operation progress: `W32_TEXT(en, it)` of `w32/ui_language.h`; the comctl32 edit menu gets a `LANGUAGE 0x10, 1` twin in `editmenu.rc` | a handful of fixed texts in core DLLs; the resource twin is loaded by FindResource for the UI language like Windows; every DLL using the helper imports `GetUserDefaultUILanguage` (a test checks the recipes) |
| S8 | `audio/files.c` asks `FindResourceW` for WAVE resources instead of `LdrFindResource_U(..., 0x409)` | the only core lookup that pinned US English |
| S9 | CiukiDOS: `CIUKI_DOSVM_BOOT_ITALIAN` (8) from the DOS Box when `ciuki_intl_dos_country()` is 39; the VMM answers INT 21h 38h/6501h with country 039 (FreeDOS `it_437`, code page 437 kept) and 6523h with S/N; the CIUKISH startup query returns DX=39 and CIUKISH starts `C:\IT\COMMAND.COM` (the pinned `CMD-IT.COM`) with `C:\IT\` as its COMSPEC directory | country information is served by the VMM, so no `COUNTRY=` line (the DFV2 bind still requires the kernel's country-1/CP437 package); FreeCOM's official Italian build, no rebuild |
| S11 | Setup asks the language on its first page (Welcome): "Language: ( ) English ( ) Italiano", each language named in itself; the choice calls infra's `st_language_choose()`, rebuilds the page in that language and becomes `Language=` of the installation | localization.md D7; one page fewer than a separate language page, no page-index change |
| S12 | Setup strings: the page copy, help lines, buttons, footer, components, keyboards, tips and copy errors marked (`N_()` tables translated at use, `_()` elsewhere), catalog `apps/setup/po/it.po` (240 strings); the welcome sentence's release name becomes `%s` | infra interface; Italian pages checked against the layout bounds of the English test |
| S13 | Lead decision 2026-11-09: DOS stays on code page 437 with country 039 (localization.md section 9); FreeCOM's Italian strings use only 82h 85h 8Ah 8Dh 95h 97h, all CP437 | upper-case À È Ì Ò Ù do not exist in CP437; 850 would break box drawing |
| S14 | CiukiDOS mode: `realmode.h` writes `COUNTRY=039` and `SHELL=C:\SYSTEM\DOS\REALDOS.COM /IT` for Italian; REALDOS.COM starts `C:\SYSTEM\DOS\IT\COMMAND.COM` (installed from the guest's pinned Italian FreeCOM); the Control Panel Startup Disk writes an Italian menu, messages, README (CP437) and `COUNTRY=039` with the Italian shell from `/system/rescue/IT` | the physical kernel has no VMM bind: FreeDOS's hard-coded country 39 applies directly |
| S15 | GetKeyNameText follows the keyboard layout as in Windows (kbdit names for an Italian layout) | Windows takes key names from the layout DLL |
| S16 | TAPI (Dialing Properties, Modems, modem wizard, Location Information) through `W32_TEXT`; Setup's hardware rows keep an English copy for HARDWARE.TXT; time zones use the Windows Italian names (msgids spell "&" as "and") | diagnostics stay English; scripts/l10n.py treats "&" as an accelerator |
| S10 | Code page 850 is **not** switched on: CP437 and CP850 place à è é ì ò ù at the same codes, while CP850 would change the DOS-window font, the IFS short-name/Unicode mapping (`fs/path.c`), the NLS tables the bind checks and box-drawing characters games use | recorded as an open item for the lead (needs a VMM/IFS design and QEMU evidence); FreeDOS ships `it_437` for exactly this pairing |

## Tests (host, nice 19)

- `tests/host/netsurf/test_l10n.py` (new, 6): supplement parity and
  conversions, `check_language()` refusals, patch 0028 keys, catalog complete
  and compiled (`gettext` reads `netsurf.mo`), lint `--area netsurf --max 0`,
  real host front end: `file:///missing` gives "Non trovato" / "Not found",
  about:welcome "Benvenuti su NetSurf" / "Welcome to NetSurf", an explicit
  `LANGUAGE` still wins. Fails on the old code (no `it/` resources, no
  catalog, no `LANGUAGE` selection).
- `tests/host/win32/test_l10n_win32.py` + `l10n_win32_test.c` (new): the
  Italian FormatMessage table (UI/explicit/system default, parity of all 69
  ids, `%1/%2` kept, UTF-16 accents), `LANG_NEUTRAL` module lookups, the
  helper, every `W32_TEXT` pair (keys, ellipses, conversions), the import
  recipes, the Italian EDITMENU, the ntdll exports. The C test fails on the
  old `message.c` (9 failures).
- `tests/host/win32/adapter/runtime_tests.c` (`test_loader.py`): a compiled
  resource with 1033 and 1040 entries: `LANG_NEUTRAL` gives US English before
  publication, Italian with an Italian user, the system language for
  `SUBLANG_SYS_DEFAULT`, English for an English user over an Italian machine.
- `tests/host/dos_file_h50_test.inc` (`tests/host/dos/run_file_api.sh`
  file-api group): country 039 information over the kernel table, 6501h
  header, 6523h S/N, code page 437 unchanged, country 1 restored.
- `tests/host/dos/session_environment_test.c` (`test_session_shell.py`, x86emu
  on the assembled CIUKISH.COM): countries 1/39/49/none times nine
  environment answers; `test_italian_freecom_is_pinned_and_installed`.
- `tests/host/abi_layout_test.c`: `CIUKI_DOSVM_BOOT_ITALIAN` 8,
  `CIUKI_DOSVM_BOOT_FLAGS` 15 (test_display_driver_model `test_abi_oracle`).

- `tests/host/setup/setup_test.c` + `run.py`: the Welcome language choice
  (radio state, answer, `st_language_choose("de")` refused) and every page
  rendered in Italian within the English layout bounds (17 `it-*` goldens;
  the repair page overflowed by 12 px until its Italian text was tightened);
  English frames unchanged except `welcome` (the new language row).

Renders (review copies, not tracked): `build/codex/fx-l10n/setup-ext/`.
