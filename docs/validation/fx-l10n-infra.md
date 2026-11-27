# fx-l10n infra: message catalogs, UI language plumbing, Italian pilot

Directive: `docs/directives/fx-l10n.md`, lane 1 (`infra`). Design, sources
and the shared glossary: `docs/design/localization.md`. Date: 2026-11-09.

## Defect class

Before this change CiukiOS had no way to show its interface in another
language: every user-visible string was an English literal, the "UI
language" was a fixed "English" label on the Regional Settings page,
`GetUserDefaultUILanguage`/`GetSystemDefaultUILanguage` always returned
0x0409 and `FindResourceA/W` always asked for 0x0409, so even the Italian
resources already inside the reused Wine DLLs (language 0x0010, measured
in `comdlg32.dll`, `shell32.dll`, `comctl32.dll`) could never load. The
whole class (native programs, Win32 programs, DOS VMs, Setup, the image)
gets one mechanism here; the translation lanes fill it.

## Sources checked

- Windows 98 Resource Kit, appendix A (`build/rskt/wrkappa_1..4.htm`):
  local editions, code page 1252, regional settings set the MS-DOS code
  page and country "without changing the OS language", `locale=L0410`,
  Italian keyboards `00000410`/`00010410` (Italian 142), DOS code page fixed
  at Setup (Changecp).
- Microsoft Learn: GetUserDefaultUILanguage, GetSystemDefaultUILanguage,
  GetUserDefaultLCID, User Interface Language Management, MUI,
  FindResourceEx, MS-LCID (0x0410).
- GNU gettext manual (PO, contexts, plural forms, MO format, c-format,
  locale variables), POSIX XBD chapter 8, CLDR plural rules (Italian
  `one: i = 1 and v = 0`).
- Upstream Italian already present: Wine po/it.po resources (measured
  0x0010 entries in the built upper DLLs), NetSurf 3.11 FatMessages (1251
  `it.*` lines), FreeCOM `strings/italian.lng`/`italian.err`, FreeDOS
  `COUNTRY=039,850`.

## Decisions (details in the design, section 2)

GNU MO catalogs in `/System/Locale/it/LC_MESSAGES/<domain>.mo`; one domain
per source directory; a header-only weak runtime (also in `libciuki.a`);
resolution `set_language` > `LC_ALL` > `LC_MESSAGES` > session
`desktop.cfg` > machine `desktop.cfg` > English, with `LANG` left to the
G24 formats; `LC_MESSAGES` passed to desktop children; Setup's
`Language=` answer and machine default; per-user Display language in
Control Panel (next logon); Win32 UI language from the same files;
`FindResource` asks for the UI language; DOS country/code page switch
39/850; trial image option `scripts/ciuki_language_setup.py`.

## Evidence (host, this worktree)

| Check | Result |
|---|---|
| `python3 scripts/l10n.py check` | 73 marked strings, catalogs complete |
| GNU `msgfmt -c --check-accelerators=&` on `apps/desktop/po/it.po` | passes |
| Python `gettext.GNUTranslations` and `msgunfmt` read the compiled MO | equal to the PO |
| `tests/host/l10n` (runtime under ASan/UBSan, tool, settings, Setup writer, Win32 wiring, fonts, pilot) | see the report |
| Pilot frames 1024x768 (`test_pilot.py`) | English identical with no catalog / English / `LC_ALL=C`; Italian differs |

Review renders: `build/codex/fx-l10n/infra/start-it.png`,
`settings-it.png` and their English pairs.

## Still to verify on QEMU / hardware

See `build/codex/fx-l10n-infra.md` ("Needs QEMU or hardware").
