# fx-browser2-grid: CSS Grid Layout in NetSurf

Directive: [fx-browser2-grid](../directives/fx-browser2-grid.md), stage B2 of
[fx-browser2](../directives/fx-browser2.md). The work is in
`sdk/netsurf/patches/0036-fx-browser2-grid.patch` and applies after 0035 cssmath.

## Why

The target site has 51 `display: grid` rules and 76 `grid-template-columns` values.
They cover the hero, cards, service lists, the footer, the page header and the
carousel. NetSurf 3.11 maps grid to block in `box_construct.c`. Upstream NetSurf
master (2026-11) still has no grid layout. While measuring the site I found two
more gaps:

- NetSurf's flex layout ignored `justify-content` (`space-between`, `center`,
  `flex-end`), which affects the top bar and the navigation.
- No UA rule hid elements that carry the HTML `hidden` attribute, so the
  mobile-menu button became a grid item.

## Sources

* [CSS Grid Layout 1](https://www.w3.org/TR/css-grid-1/):
  * explicit grid: 7.2, `repeat()` and auto-repeat in 7.2.3, areas in 7.3,
    `grid-template` in 7.4, implicit tracks in 7.6;
  * placement 8.3–8.4 and the auto-placement algorithm 8.5;
  * alignment, section 10;
  * the track sizing algorithm 11.3–11.8: initialise, resolve intrinsic sizes,
    maximise, expand flexible tracks including the indefinite case, stretch auto
    tracks.
* [CSS Box Alignment 3](https://www.w3.org/TR/css-align-3/):
  * `justify-items` and `justify-self`;
  * `place-items`, `place-self` and `place-content`;
  * the `start`/`end`/`self-start`/`self-end`/`normal` keywords;
  * gutters, section 8.
* [CSS Flexbox 1 section 8.2](https://www.w3.org/TR/css-flexbox-1/#justify-content).
* [HTML Living Standard 15.3.1](https://html.spec.whatwg.org/multipage/rendering.html#hidden-elements):
  `[hidden] { display: none }`.

## Decisions

1. **New code, because there is no upstream grid.** No NetSurf release, branch or
   fork implements grid. A Rust or C++ layout library such as Taffy or Yoga would
   bring a second layout model and a new toolchain into the browser. The
   implementation therefore follows the specification algorithms section by
   section, in `content/handlers/html/layout_grid.c`. This is the only stage of
   the programme that writes a layout algorithm instead of porting one.
2. **Box tree.** A grid container becomes a `BOX_FLEX` or `BOX_INLINE_FLEX` box
   through `ns_computed_display`. Its children are therefore blockified exactly
   like flex items (css-grid-1 section 6.1 asks for the same), and redraw, hit
   testing and scrolling are shared. `layout_flex()` hands grid containers to
   `layout_grid()`, and `layout_minmax_block()` calls `layout_grid_minmax()`.
3. **Values.** Grid properties travel the deferred (custom) path that `gap`
   already uses, so `var()` works in them. The parsed values are interned
   process-wide in `libcss/src/parse/grid.c` and the computed style keeps 12 ids in
   `css_computed_style_i.ciuki_grid`. These ids take part in arena hashing and
   equality as raw bytes. The bounds are 8,192 records, 1 MiB, 256 tracks per list,
   1,024 area cells, 4,096 names, 512 tracks per axis at layout and 4,096 items.
4. **Minimum contribution.** An item's specified `min-width` is its minimum
   contribution; the site sets `min-width: 0` on its hero columns. Otherwise the
   minimum contribution is its min-content width (section 6.6, automatic minimum
   size, for overflow visible).
5. **Alignment.**
   * `normal`/`stretch` stretches an auto-sized item. `start`, `end` and `center`
     place it.
   * `justify-content` with `normal`, the libcss initial value `flex-start`,
     stretches auto tracks, as in section 11.8.
   * libcss has no `normal` value for `justify-content`. An explicit
     `justify-content: start` therefore also stretches auto tracks. This is a
     recorded deviation.
6. **Not implemented.**
   * Named grid lines: they are parsed and dropped. A named line that is not an
     area name places the item automatically.
   * Subgrid and masonry.
   * Baseline alignment, treated as start.
   * Absolutely positioned grid children are laid out by the existing
     absolute-positioning code against the container, not against a grid area.
7. **Flex `justify-content`.** Free space on each line is distributed for all six
   values, and the gutters are kept.
8. **The `hidden` attribute is a presentational hint.** It sits in
   `content/handlers/css/hints.c` as display none with zero specificity, not in a
   UA stylesheet rule.
   * Measured: a universal `[hidden]` selector in `default.css` raised the
     slow-UI fixture of `test_network` from 29–32 box-construction slices to
     121–140. libcss evaluates universal attribute selectors on every element.
   * A hint gives the same cascade result: author `display` declarations still
     override it.

## Tests

`tests/host/netsurf/test_browser2.py`, class `GridTests`, renders with the real host
NetSurf:

* `test_grid_layout` renders `fixtures/browser2-grid.html` at 640×480 and checks
  33 measured positions and sizes in ten grids:
  1. `100px 1fr 2fr` with a gutter;
  2. `repeat(3, minmax(0, 1fr))` with the `gap` shorthand;
  3. `repeat(auto-fit, minmax(min(100%, 100px), 1fr))`;
  4. `grid-column: 1 / -1`;
  5. `grid-template-areas`;
  6. `grid-auto-flow: column` with `calc()` implicit columns;
  7. auto row height and stretch;
  8. `place-items: center`;
  9. explicit `grid-row`/`grid-column` with auto placement around them;
  10. `inline-grid`.
* `test_flex_justify_content_and_hidden` checks five `justify-content` values and
  the `hidden` attribute.
* `test_grid_fallback_text` covers text items and an empty grid.

All of these fail on the code before the patch, which laid every grid out as a block,
put flex items at the start and drew `[hidden]` elements.
