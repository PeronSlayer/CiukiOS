# fx-browser2-ui: browser window controls

Directive: [fx-browser2-ui](../directives/fx-browser2-ui.md), stage B7 of
[fx-browser2](../directives/fx-browser2.md). Design reference:
`docs/design/ciukios-design-language.md` (the toolkit's own controls: nothing is
drawn by the browser itself).

* Patch: `sdk/netsurf/patches/0041-fx-browser2-ui.patch` (frame-paced scrolling in
  `frontends/framebuffer/gui.c`).
* Port files: `sdk/netsurf/port/chrome_ui.c/.h` (controls), `tabs.c/.h` (tab list),
  `suggest.c/.h` (address suggestions), `smooth.h` (easing), `chrome.c` (integration),
  `surface.h` (`CIUKI_BROWSER_TOP` 36 to 58), `po/it.po` (Italian strings).
* Tests: `tests/host/netsurf/test_browser2.py` (`ChromeUiTests`),
  `tests/host/netsurf/chrome_ui_test.c`; `surface_test.c` and `nsfb_test.c` follow the new
  top height.

## What changed

* **Tab strip.** A `DU_TABS` row (22 px) above the toolbar. A tab holds an address, a title and
  a scroll offset (`ciuki_tab`, at most 8). The window shows one page: leaving a tab saves its
  scroll offset, entering one navigates to its address (the page comes from the content and
  fetch caches) and restores the offset once loading ends. Titles update from the page; a blank
  tab reads "New tab" / "Nuova scheda"; a tab without a title shows the host.
  Keys: Ctrl+T new tab, Ctrl+W close, Ctrl+Tab / Ctrl+Shift+Tab next/previous (wrapping).
  Mouse: a click selects, a middle click closes, the toolbar's New tab button opens one.
  The last tab is not removed, it becomes blank. A ninth tab is refused with a status message.
* **Toolbar.** Nine icon buttons (Tango icons, tooltip = the name): Back, Forward, Reload, Stop,
  Home, Bookmark, New tab, New window, Wallpaper; the address box follows.
* **Address box and suggestions.** The box is an editable combo with the toolkit's suggestion
  mode. Typing searches the bookmarks (the hotlist) and the visited pages (`urldb`, at most 256
  candidates) and drops down at most 8 rows ("title - address"). A candidate matches when every
  typed word occurs in its address or title (ASCII case-folded). Rank: where the first word
  matches (address start after the scheme and `www.`, then a word start in the address, then a
  word start in the title, then anywhere), bookmark before visited page, visit count, recency.
  The same address is listed once and the bookmark wins. Enter opens what was typed; choosing a
  row opens its address.
* **Smooth scrolling.** The wheel, arrows and page keys ease the page: every 16 ms it covers 3/8
  of the distance left (at least one pixel, never past the target), through the existing pan
  machinery; steps add up. A 100 px wheel detent ends in 12 frames (192 ms), 1000 px in 17. The host
  capture and the frame bench scroll immediately so no measurement depends on timers.
* **Bookmarks, history, downloads.** Bookmarks and History are the existing profile pages
  (`Bookmarks.html` Ctrl+B, `History.html` Ctrl+H, same bar); the downloads panel is the
  existing File Download progress and Download Complete dialogs (Open, Open folder). They were
  not redesigned: see "Remaining" below.
* **Strings.** Every new string goes through `_()`/`N_()` and `po/it.po` (domain `netsurf`).

## Tests

```bash
python3 -m unittest tests.host.netsurf.test_browser2.ChromeUiTests   # 2 tests, ASan+UBSan
python3 -m unittest tests.host.netsurf.test_surface                  # 3 tests
```

* `chrome_ui_test unit`: the tab list (open after the active tab, close choosing the right
  neighbour then the left, the last tab becomes blank, the bound of 8, wrap-around next/previous,
  labels cut on UTF-8 boundaries), the suggestion ranking (position beats bookmark beats visits,
  dedupe, bounds, empty query, multi-word), the easing (every distance from -5000 to 5000 px
  arrives without overshoot in under 64 frames; 1000 px in at most 20 frames, under 0.4 s) and
  the control layout (tab strip shown/hidden, pop-up button room, suggestion addresses).
* `chrome_ui_test frame`: the toolkit renders the strip, toolbar, address box, suggestion list and
  status bar for three scenarios (`single`, `tabs`, `suggest`) at 800x600 and 1024x768 in English
  and Italian (12 frames). The Italian run uses the compiled `it` catalog
  (`LC_MESSAGES=it_IT.UTF-8`, `CIUKI_LOCALE_DIR`); an English frame differs from the Italian one
  in every scenario; the 12 SHA-256 digests are pinned in `CHROME_UI_FRAMES` after a visual
  review of the PNG copies (`CIUKI_B7_SHOTS=<dir>`).
* The interaction layer (`tab_switch`, `tab_new`, `tab_close`, the `URL` suggestion events) lives
  in `chrome.c`, which needs the NetSurf core and is compiled only into the target browser;
  the logic under it (tab list, suggestions, easing, layout) is what the host tests exercise.
  The glue is checked by the target-flag compile and by the NetSurf host build (it links
  `chrome.c` against the real core, `JsTests`/`VisualTests` run through it).

## Remaining

* No dedicated bookmarks/history/downloads panels (the pages and dialogs above are kept).
* Tabs are virtual: one NetSurf browser window navigates on switch, so a page's in-memory state
  (form fields, JS state) is not kept per tab; only address, title and scroll are.
* No mouse close button on each tab (the toolkit's tab control has none): middle click and
  Ctrl+W close.
* The interaction path of the glue was not driven on a running target (no QEMU in this
  package).
