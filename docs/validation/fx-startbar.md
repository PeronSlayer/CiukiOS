# fx-startbar: a thinner top bar with the Start tab integrated

Directive: `docs/directives/fx-startbar.md` (in git history) (owner request 2026-11-17: a
thinner bar and the Start button integrated into it; owner sketch
`build/codex/5.png`, lead mockup `build/codex/startbar-mockup.png`).

## Sources

- Fitts's law and screen edges/corners as "infinitely deep" targets; the
  Windows 95 Start button left a dead pixel at the corner, fixed in later
  versions: Jensen Harris, *Giving You Fitts* (Microsoft blog archive,
  <https://learn.microsoft.com/it-it/archive/blogs/jensenh/giving-you-fitts>);
  Nielsen Norman Group, *Fitts's Law* (<https://www.nngroup.com/articles/fitts-law/>).
- Notification area: 16x16 icons (Windows UX guide, *Standard Icons*,
  <https://learn.microsoft.com/windows/win32/uxguide/vis-std-icons>; *Notification
  area*, <https://learn.microsoft.com/windows/win32/shell/notification-area>).
- Short date in the user's locale: `GetDateFormat` with `DATE_SHORTDATE`
  (<https://learn.microsoft.com/windows/win32/api/datetimeapi/nf-datetimeapi-getdateformata>);
  CiukiOS Regional Settings defaults `M/d/yy` (en_US) and `dd/MM/yyyy`
  (it_IT), `sdk/libciuki/regional_model.h`.
- Keyboard: Windows 98 General Keyboard-only Commands (Ctrl+Esc, Esc puts
  the focus on the Start button; after the Windows key Esc only closes the
  menu), already implemented in `apps/desktop/shell.c` (KB-13).
- Calendar: H. Hinnant, *chrono-Compatible Low-Level Date Algorithms*
  (<https://howardhinnant.github.io/date_algorithms.html>), the algorithm the
  shell already used, moved unchanged to `compositor.c`.
- Visual design: CiukiOS design language (`docs/design/ciukios-design-language.md`);
  Windows 98 is the reference for behaviour only.

## Defect class and fix

`DESK_BAR` (32 px) was one constant for two different things: the top bar
(Start, tray, clock) and the bottom taskbar's minimum height. Every
placement (work area, maximised windows, icon grid, desktop band, drop
targets, menus, tooltips, tray popups, notifications, wallpaper margins,
magnifier, Safe mode labels, DOS placement, the Win32 `SPI_GETWORKAREA`
default and the runner's screen observer) assumed both were 32 px. The
constant is removed: `DESK_TOPBAR` (24, `DESK_TOPBAR_BASE`) and
`DESK_TASKBAR_H` (32, `DESK_TASKBAR_BASE`, the configurable taskbar's
minimum), `DESK_BARS` their sum. Each of the 172 former uses (82 in
`apps/desktop`, the rest in host tests and the runner) was classified by the
bar it keeps clear of. `test_start_orb.py`
`test_no_shared_bar_height` fails on any new `DESK_BAR` use. The Win32 work
area default is now `{0, DESK_TOPBAR_BASE, w, h}` (it still ends at the
screen's bottom, unchanged).

Other placement defects found and fixed in the same audit:

- The Start tooltip ("Click here to begin.", tooltip 8) had no anchor and
  fell back to the clock's: it appeared at the top right. It now hangs under
  the tab, aligned with the caption.
- The tray clock reserved its width from the current second's text, so the
  tray icons moved by a pixel as proportional digits changed. The time
  column is now the widest time of the configured format and the date column
  the widest date of the current month (two-digit day), with digits measured
  at their widest: nothing moves while the clock runs.
- The Start menu dropped from below the pill (x 3, y 32); it now hangs from
  the tab at (0, 24) and its shadow is not cast up over the bar.

## Decisions

- The bottom taskbar keeps its 32 px minimum: the owner asked for the Start
  bar to be thinner; task buttons with a 16 px icon and a caption keep
  their height. The top bar is 24 px, the window title height.
- The tab is a fixed 84 px (96 dpi; scaled with the bar): "Start" ends at
  x 62 and "Avvio" at x 68, both before the curve at x 72.
- Hit area: the whole tab box, including the screen corner (0, 0) and the
  corners beside the curve (more forgiving than the visible shape).
- Open state: the tab takes the Start menu's surface and the menu loses its
  top edge under the tab; tab and menu read as one shape (the design
  language's rule that a selected tab joins its page), pressed in by a
  shadow along the top.
- Colours: Ciuki Blue `start` becomes the tab's blue `#3b6a9c` with white
  `start_text` (the role was only used by the Control Panel's theme
  preview); the tan stays the accent (`topbar_accent`) and colours the
  keyboard focus ring.
- No animation: every state is a single repaint of the 87x24 tab box; the
  coverage masks are computed once per size (8x8 supersampling, integer).
- High Contrast and classic schemes draw the same shape flat (face, outline
  in `topbar_edge` or, when it does not stand out, `topbar_text`, dotted
  focus ring).
- The date is the Regional Settings short date, so the Italian installation
  shows `01/01/1970` and the English one `1/1/70`.

## Host evidence

See `build/codex/fx-startbar-report.md` for the suites and their numbers.
Review frames: `build/codex/fx-startbar-frames/` (after) and
`build/codex/fx-startbar-before/` (before, the 32 px bar with the C2 pill).

## Round 2 (owner refinements, 2026-11-18)

- **Clock capsule.** The time and the date sit in one recessed pill that
  follows the Start tab's shape (semicircular ends, 1 px outline). The gap is
  5 px. The wide gap of round 1 came from the date column, reserved for a
  two-digit day: the column is now the shown date with its digits at their
  widest, so the date follows the time and the tray moves at most once a day
  (at midnight, through `desk_shell_clock_damage`, as before). Clicks,
  tooltip and Date/Time behaviour are unchanged; the hit box is the capsule.
- **Language chip.** The Windows 98 internat-style navy square is replaced by
  a 24 x 18 pill in the Start tab's colours with the bold two-letter code.
  Its slot is 8 px wider than an icon; the tray reserves the difference.
  Contrast at 16 bpp: white on the tab blue (`#3b6a9c`) is 5.6:1, and the
  code has a 1 px shadow.
- **Hover.** Both lighten under the pointer (hover targets 1 and 9 damage
  their boxes when entered or left).
- **Cost.** The pills' straight parts are plain fills; only the round ends
  are supersampled (4x4), so a clock repaint costs about one fill of 140 x 18
  pixels.
