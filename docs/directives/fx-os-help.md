# fx-os-help: display the help that existing F1 requests already open

- **Written:** 2026-11-03 23:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-os-help`, branch `wt/fx-os-help` from `wt/beta-img16` (`1a66f0be7`).
- **Source:** the lead-commissioned desktop-OS gap audit `build/codex/os-gap-audit.md` (main tree), item 5, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it. Follow Windows 98 behaviour; the Windows 98 Resource Kit text is readable at `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read-only, never copied into tracked files).

## Audit item 5: display the help that existing F1 requests already open

**Inventory rows:** HP-5. **Verified state:** substantive partial.

**Evidence:** `apps/accessories/help_chm.c:114` installs parsed text/link/anchor pages; it is not an HTML layout surface. `docs/design/help-everywhere.md:106` explicitly lists HLP font/bitmap/table/popup and CHM layout/index limitations, and `:119` notes the existing-window requirement for the Win32 bridge. `tests/host/desktop/help_formats_test.c` and `test_help_formats.py` cover decoding/navigation, not faithful page layout. `fx-inventory-report.md` supplies reconciliation history; its corresponding HP-5 row remains partial. No later top-level report inspected closes those rendering/API limits. Native Start Help and desktop F1 are already implemented.

**Implement:** prioritize readable HLP pages with inline images/font runs and true context popups, and passive CHM page rendering with images, anchors and Contents/Index navigation. Route HWND-less WinHelp requests through an authenticated broker instead of requiring a pre-existing desktop window. Preserve Back history across cross-file navigation. Unsupported active content/macros must retain explicit failures; do not turn arbitrary help macros into program execution as part of this scope.

**Windows behavior/source:** [WinHelpA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-winhelpa) defines request routing/context semantics. Resource Kit “Checking for Common Issues” (`wrkc27_1.htm`) and its Help-based troubleshooting procedures establish usable help as a user workflow. Local owner-provided HLP/CHM files are read-only test inputs, not redistributable fixtures.

**Host tests:** generated HLP/CHM fixtures with independent expected text, images, bounds, popup dismissal, context IDs, cross-file Back, bad/missing topics, and HWND-less launch/lifetime. Verify a real help request from an authored PE reaches the selected topic; retain existing malformed-parser and navigation cases. Add render comparisons beyond “stream decoded.”

**Size:** L. **Files/ownership:** `apps/accessories/help_hlp.c`, `help_chm.c`, `help_markup.c`, `helpfile.c`, `help_view.c`, `help_navigation.c`, Win32 Help bridge/broker glue; help fixtures and `tests/host/desktop/test_help_formats.py`. Keep all help rendering/broker changes together.

## Rules

Those of `launch-codex.sh`. Host tests only, one at a time, `nice -n 19`; run the focused tests that prove the change rather than whole-repository suites (owner instruction 2026-11-03: the workstation is shared). The report goes to `build/codex/fx-os-help-report.md`.
