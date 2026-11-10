# fx-l10n-gaps: closing the gaps of the complete Italian language

Directive: `docs/directives/fx-l10n.md` (owner decision 2026-11-09). Branch `wt/fx-l10n-gaps`
from `wt/beta-img34it`. Gaps are the ones reported by the five lane reports
(`build/codex/fx-l10n-*.md`).

## Sources and decisions

Glossary and style: `docs/design/localization.md` section 7 (Windows 98/XP Italian, imperative
buttons, infinitive instructions, impersonal errors, accents). Microsoft Italian terminology:
<https://learn.microsoft.com/globalization/reference/microsoft-terminology>. gettext message
catalogs and `c-format`: <https://www.gnu.org/software/gettext/manual/html_node/PO-Files.html>.
`strerror` is a C library function with a fixed English table (POSIX,
<https://pubs.opengroup.org/onlinepubs/9799919799/functions/strerror.html>); the C library is
the pinned newlib build, so the Italian text is a separate table, not a patch of newlib
(patching would change the pinned patch hashes of `config/sdk-pins.json` and force an SDK rebuild).

| Gap | Decision |
|---|---|
| 1 hwreport | Domain `hwreport` marked and translated (111 strings). The report body is the exact preview and export, so its prose and labels are translated; section tags (`[CPU]`, `[SMBIOS]`) and the register-level `key=value` records (`parent=%u origin=%u`, `Mode %04x ...`) stay English with `l10n-ignore`, so support tooling and developers read every report alike. `hr_summary` and `hr_privacy` are `N_()` tables translated at use (window labels and report). |
| 2 libdeskui | Verified: libdeskui's own strings are translated (lint 0, catalog complete). The English the apps lane saw came from callers that passed unmarked button texts (`"&OK"` in Files; the hwreport buttons), which only the extended lint can see. Fixed at the callers. |
| 3 fm_disk_tools | The desktop menu and the first-start shortcut creation translate the labels with `D_("files", label)`. |
| 4 strerror / scandisk | `ciuki_strerror(int)` (`sdk/libciuki/intl_runtime.h`, table in `sdk/libciuki/intl_strerror.h`, declared in `<ciuki/intl.h>`): Italian table when the UI language is Italian, else the C library's `strerror`. All window, dialog, notice and shell-output call sites of the apps use it (52 files); stderr diagnostics keep `strerror`. `scandisk_text()` is translated through `scandisk_report_text_tr()` in `src/kernel/include/ciuki/scandisk_text.h`; `scandisk_report_text()` (the kernel startup report and `SCANDISK.LOG`) stays English, so the system log reads the same in every language. |
| 5 lint | `scripts/l10n.py lint` now also reports `&`-accelerated labels, a capitalized single word passed directly to a UI call, and format strings that carry a sentence (`"%s appears more than once."`). Identifiers, registry keys, file names, path templates (`%s/Application Data/...`) and unit formats (`%llu KB`) stay quiet; `l10n-ignore` is still the escape. |

## What the extended lint found (all fixed)

Format-first sentences never reached the old lint: AutoPlay refusal and title, Win16 and invalid
Win32 refusal texts, the "is not in /Programs" notice, the first-start games summary, the file
Properties text, the shortcut and system-folder property text, the process-memory lines, the
ScanDisk notice tail, the Setup error footers, "Attempt %u of %u.", the answer-file duplicate-key
text, the rescue log summary, the Briefcase state sentence, and 24 hardware report lines.
Ignored with a reason: the modem status line (signal names), the HTTP scanner request, the
SFC system-log line, the lead diagnostics stage text, the Setup HARDWARE.TXT processor line, the
Paint zoom factors and the DOS real-mode batch text.

## Known limits

- `scandisk_grouped()` groups digits with a comma (the Windows 98 English log style); the Italian
  window keeps it. A locale-aware separator needs the regional model in the shared kernel header.
- The libc `strerror` itself stays English for programs that do not use `ciuki_strerror`.
- `apps/terminal` keeps its own `term_strerror` (already translated).

## Tests

`tests/host/l10n/test_gaps.py` (with `gaps_test.c`): lint fixtures and zero in every area,
complete catalogs, Italian and English `ciuki_strerror`, Italian user text with English log for
ScanDisk, header and catalog agreement for the ScanDisk literals, translated hardware report with
English tags, the Files disk-tool labels. It fails on the previous tree (no `ciuki_strerror`,
non-zero lint, untranslated report).
