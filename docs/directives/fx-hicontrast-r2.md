# fx-hicontrast round 2: the Windows 98 colour scheme data (AC-4)

- **Written:** 2026-10-29 15:04 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-hicontrast`, branch `wt/fx-hicontrast`; round 1 is committed (`0f86e6538`, Win32 queries, colours and notifications).
- **Input:** your round-1 report. B.1 stopped for lack of authoritative scheme data.

## Scope

1. **Find the colour values from sources that publish them** (use web search), in this order of preference:
   1. ReactOS: its classic Appearance schemes, as registry data in `boot/bootdata/hivedef.inf` or `hivecls`, or in `dll/cpl/desk`;
   2. Wine's desk/theme data, if any;
   3. archived Windows 98 `HKEY_CURRENT_USER\Control Panel\Appearance\Schemes` exports and the documented `SCHEMEDATA` binary layout, from Microsoft documentation or reputable archives.

   Record each source with its URL and the licence: all licences are allowed, keep the notices.
2. **Implement every Windows 98 scheme** of Display ▸ Appearance and the 12 High Contrast selections of Accessibility Options, with their colours, plus fonts and metrics where the data gives them. Large-font variants use the G23 metrics if present; otherwise record them as remaining.
3. **Tests:** each scheme's colour table checked against the source data, and the contrast ratios of the High Contrast ones.
4. Update AC-4 to its real status.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-hicontrast-r2-report.md`.
