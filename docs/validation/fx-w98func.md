# Windows 98 shell behaviour follow-up (fx-w98func)

Research and implementation decisions:

- The owner's read-only Windows 98 Resource Kit extraction, Appendix G,
  `wrkappg_1.htm:170` and `:178`, distinguishes Alt+double-click Properties
  from Shift+double-click Explore. `wrkappg_2.htm` and `wrkappg_4.htm` cover
  task switching, taskbar focus, context menus and Windows-key commands.
- Microsoft's [Windows Interface Guidelines, preliminary February 1995
  edition](https://www.ics.uci.edu/~kobsa/courses/ICS104/course-notes/Microsoft_WindowsGuidelines.pdf),
  PDF page 58, pairs Alt+double-click and Alt+Enter as object Properties
  gestures. Both must dispatch before normal activation, including when
  Shift is also held. Caption double-click remains a window operation.
- The Resource Kit shell chapter `wrkc06_2.htm:114–175` describes taskbar
  and Quick Launch customisation. Active Desktop HTML remains excluded by
  the owner; this does not exclude ordinary shell keyboard/mouse behaviour.
- Microsoft's [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links)
  describes persisted targets and resolution. Reuse the merged Files link
  sheet and built-in launch identities rather than introduce another editor.
- The base stages the complete pinned Wine Help providers through
  `scripts/win32/wine_help.py` and `scripts/build_image.py`, including the
  existing binary index, popup and browser adapters. The earlier Y06 row
  described the native fallback. Current implementation must be assessed
  against those production providers. Compare upstream
  [WinHelp macros](https://github.com/wine-mirror/wine/blob/wine-10.0/programs/winhlp32/macro.c),
  [HTML Help](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/hhctrl.ocx/chm.c)
  and Microsoft's [text popup command](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/htmlhelp/hh-display-text-popup-command)
  / [HH_POPUP](https://learn.microsoft.com/en-us/windows/win32/api/htmlhelp/ns-htmlhelp-hh_popup).
  Do not replace these providers with new native parsers. The native launch
  helper must accept the uppercase `/mnt/D` spelling emitted by USER's
  `native_path`, as well as lowercase mount spellings, on every drive.
- Taskbar order: [Microsoft's taskbar documentation](https://learn.microsoft.com/en-us/windows/win32/shell/taskbar)
  describes buttons associated with eligible windows, and
  [Raymond Chen's description](https://devblogs.microsoft.com/oldnewthing/20031229-00/?p=41283)
  explains creation on visibility. The implementation decision inferred from
  this model is to retain creation order across activation/minimization and
  client-slot reuse. Existing geometry and keyboard traversal used reusable
  slot indexes. Use one private creation sequence for both, including overflow
  page selection; keep owned-window task eligibility unchanged.

The audit's second pass and the implementer's report distinguish source evidence
from executed host assertions. They do not assert guest or hardware acceptance.
The report is `build/codex/fx-w98func-report.md`.

Interaction raster review: the `HEAD` replay matches every pre-existing pinned
frame. The corrected task order changes exactly five frames, all only within
the taskbar strip: alt-esc/alt-tab/modal-owner/secondary-activation bounds
`(35,571)-(353,597)`, cascade bounds `(35,571)-(513,597)`. The actual windows,
switcher, dialogs, desktop and every other pixel match the reference. Reviewed
the cascade before/after and the current Alt+Tab frame; refreshed only those
five hashes. The replay's existing `--reference` mode needed its missing
tracked header/cursor/vendor dependencies added to the archive list; it now
compiles the original source without borrowing modified production headers.
