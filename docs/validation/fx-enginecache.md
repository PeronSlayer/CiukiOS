# fx-enginecache: completed frames and window visibility

Directive: `docs/directives/fx-enginecache.md`, including the lead note.
Clock checked with `date --iso-8601=seconds` before writing this record.

## Primary sources and repository comparison

- Microsoft [Window Regions](https://learn.microsoft.com/en-us/windows/win32/gdi/window-regions):
  drawing is restricted to the visible region; an allocated window surface
  does not prove that its pixels should appear on screen.
- Microsoft [Shell.ToggleDesktop](https://learn.microsoft.com/en-us/windows/win32/shell/shell-toggledesktop):
  Show Desktop hides open windows and toggling again restores them. This is
  a later Shell API reference, not evidence that this COM method existed in
  Windows 98. The owner's read-only Windows 98 Resource Kit, `wrkappg_4.htm`
  (WIN+M and SHIFT+WIN+M) and `wrkappg_2.htm` (ALT+M), separately documents
  Minimize All, its undo, and moving focus to the desktop.
- Upstream X.Org Savage
  [XAA implementation](https://raw.githubusercontent.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-savage/master/src/savage_xaa.c)
  and [acceleration implementation](https://raw.githubusercontent.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-savage/master/src/savage_accel.c):
  offscreen storage and engine completion have separate ownership rules.
  `SavageAccelSync` waits for idle; queued commands alone are not a CPU
  access boundary. Preserve CiukiOS's existing upload/frame flush ordering
  and its bounded, damage-driven cache checks unless a reproduction proves
  a defect there.

Repository comparison before implementation: `desk_show_desktop` can raise
the desktop over unminimized, non-topmost tool/popup windows.
`desk_scene_visible` expresses that rule, and the scene painter and VRAM
lookup already honor it. The independent `visible_oracle` in
`tests/host/desktop/occlusion_test.c` only tests `window`/`minimized`, both
when selecting windows to check and when selecting their occluders. Thus
it can compare a hidden window's surface against correctly painted desktop
pixels, or let a hidden window suppress checks of a visible topmost window.
The reported value `2b4a63` is Ciuki Blue's desktop color.

## Findings and implementation

Both exact reported failures reproduced before the oracle correction:

| Presenter | Sequence | Surface oracle mismatch | Visibility at the assertion |
| --- | --- | --- | --- |
| engine+cache | run 4, step 144, operation 43 | window 7, (467,135), screen `2b4a63`, surface `070708` | desktop raised, scene invisible, not awaiting erase |
| batch32 | run 2, step 159, operation 36 | window 1, (320,130), screen `2b4a63`, surface `d3af46` | desktop raised, scene invisible, not awaiting erase |

In both cases the unconditional full-composite comparison passed before the
surface oracle asserted. The same missing visibility rule affects software
rendering: the new focused scenario fails there with the original oracle.
These are false positives in the surface oracle, not evidence of stale
VRAM or reordered uploads.

Decision implemented: use scene visibility for both the windows whose
surfaces are checked and the windows that can occlude those checks. Keep
the unconditional full-frame comparison and all visible-surface checks.
No production cache, compositor, driver or public interface changes are
needed to correct the reproduced failures.

The deterministic `row_desktop_cache_visibility` (`WM_ROW=121`) runs on all
five presenters. It creates an ordinary window, an unowned tool, an unowned
popup and a topmost tool. Show Desktop minimizes the ordinary window, covers
the still-unminimized tool/popup, and leaves the topmost tool visible.
Independent pixel samples require desktop background at the hidden windows
and the actual topmost surface at its visible location. The hidden backing
stores then change; their new pixels appear immediately when Show Desktop
is undone. The cached-engine scenario first requires a real valid window
cache, limits each maintenance step to 65,536 compared pixels, and finally
requires a refreshed cache-to-screen copy. This preserves and exercises the
bounded, change-driven cache behavior instead of evading it.

The focused run reaches its PASS markers on software, engine, engine+cache,
batch32 and batch16 (26 complete-frame comparisons). LeakSanitizer then
fails at shutdown because this sandbox cannot perform its ptrace-based
thread inspection. Detection remains enabled. This is functional rendering
evidence, not a clean sanitizer-suite exit.

The complete default broad replay also reaches PASS: every deterministic row
and six randomized sequences on each of the five presenters, 30 sequences
and 12,809 frames in total. Both originally failing sequences complete.
Its only reported failure is the same LeakSanitizer shutdown restriction.

The shared occlusion replay reaches PASS for 6,019 full frames and
109,824,151 unoccluded surface pixels (four presenters, 12 sequences each),
then encounters the same shutdown restriction. The existing interaction
benchmark exits cleanly: both themes and synchronous/queued presenters
retain the bounded cache work, equal engine operations/upload counts and
lower queued request counts. Its existing sanitizer settings are unchanged.

Exact commands, results, final findings and remaining qualification are in
`build/codex/fx-enginecache-report.md`.
