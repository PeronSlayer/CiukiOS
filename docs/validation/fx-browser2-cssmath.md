# fx-browser2-cssmath: CSS math functions and logical properties in NetSurf

Directive: [fx-browser2-cssmath](../directives/fx-browser2-cssmath.md) (stage B1 of
[fx-browser2](../directives/fx-browser2.md)). Patch:
`sdk/netsurf/patches/0035-fx-browser2-cssmath.patch`.

## Why

The target site's stylesheet has 183 declarations that use `calc()`, `min()`, `max()`
or `clamp()`. Seventy-five of them set `font-size`. Twenty contain a percentage,
among them the page container `width: min(100% - var(--page-pad) * 2,
var(--page-max))`. The pinned libcss rejected all of them, so the page had no margins
and no type scale. The containers are centred with `margin-inline: auto`, a logical
property that libcss did not know either.

## Sources

* [CSS Values and Units 4, section 10](https://www.w3.org/TR/css-values-4/#math):
  grammar (10.1), `min()`/`max()`/`clamp()` (10.2–10.4), type checking (10.9),
  range clamping of the result (10.10) and bounds against expansion (10.12).
* [CSS Logical Properties 1](https://www.w3.org/TR/css-logical-1/) sections 4.2–4.4:
  `margin-block/inline[-start|-end]`, `padding-*`, `inset`, `inset-block/inline`.
* Upstream libcss master (2026-11, `git://git.netsurf-browser.org/libcss.git`,
  mirror `github.com/netsurf-browser/libcss`): `src/parse/properties/utils.c`
  `css__parse_calc_sum/product/value`, `src/select/calc.c` (Daniel Silverstone, 2024),
  and commit `cbbeaaf` "select: unit: vh and vw were swapped in px_per_unit".

## Decisions

1. **Upstream design, extended.** Upstream libcss parses `calc()` into postfix bytecode
   and resolves it at layout time with a "calculator". It has no `min()`, `max()` or
   `clamp()`, and its computed-style support covers `width` only. Rebasing the
   33-patch port on master would not deliver the site. This stage therefore follows
   upstream's grammar and its late resolution, adds the comparison functions and
   covers every length property.
2. **Representation.** A math function produces the bytecode unit `UNIT_CALC`, mapped to
   `CSS_UNIT_CALC`. The length value is an expression id in a process-wide interned
   store, `libcss/src/utils/mathfn.c`. Identical expressions share one id, so computed
   style hashing and equality stay byte-wise. The bounds are 128 nodes per expression,
   nesting depth 32, 16,384 expressions and 1 MiB. Exhausting them makes the declaration
   invalid; it never corrupts memory.
3. **Folding.** An expression made only of absolute lengths and numbers is folded to px
   at parse time. Such values never reach layout as math functions.
4. **Resolution.**
   * Font-relative and viewport units stay unresolved until layout, like plain lengths.
     A resize therefore re-resolves `vw`.
   * Each leaf uses the same rounded pixels-per-unit as `css_unit_len2device_px`, so
     `calc(2em)` lays out exactly like `2em`.
   * A percentage resolves against the basis the layout supplies.
   * `font-size` resolves at composition against the parent font size and is clamped
     to zero or more (section 10.10).
5. **NetSurf.** `nscss_is_pct()` and `nscss_pct_toint()` live in
   `content/handlers/css/utils.h`.
   * Every percentage site in `layout.c`, `layout_internal.h` and `layout_flex.c` (46
     sites, listed in the patch) treats a math function that contains a percentage
     like a percentage, and resolves it with the same basis.
   * In intrinsic (min/max-content) widths, the length part of such a function counts
     and its percentage resolves to zero, as for indefinite percentages.
   * Table column percentages and `background-position` keep their old paths: a
     percentage inside a math function resolves to zero there.
6. **Logical properties** map to physical sides at parse time. This is exact for
   horizontal-tb left-to-right text, the only writing mode NetSurf lays out. Revisit
   this when vertical or RTL layout exists.
7. **Not covered.**
   * Number-typed math functions in number-only properties: `line-height` numbers,
     `opacity`, `z-index`, `flex-grow`.
   * `round()`, `mod()`, the trigonometric functions and the `e`/`pi` constants.
   * Angle and time arguments.

   The site uses none of these.

## Tests

* `tests/host/netsurf/test_browser2.py` `CssMathTests` renders the fixture
  `fixtures/browser2-cssmath.html` with the real host NetSurf build at 640×480 and
  1024×768. It checks 21 measured geometries:
  * percentage + px, `min()`, `max()`, nested `clamp()`;
  * `var()` inside `calc()`, the page-container expression, `calc((100% - 48px) / 3)`;
  * font-size `clamp()`, case-insensitive `CALC()`, the flex `column-gap` math function;
  * `margin-inline: auto`, `padding-inline/block`, the `10vh` fix;
  * invalid `length * length` and division by zero (the earlier declaration stays).

  Relative units are compared with plain-length reference bars, so the test does not
  depend on the 90-dpi rounding.
* `test_parser_bounds` covers depth 40, 200 terms and four malformed grammars; each
  keeps the earlier declaration.
* On the code before this patch every assertion that uses a math function fails: the
  declarations were dropped.

## Site effect

At 1024×768 the home page has its 40 px page margins, centred containers, the authored
type scale and the navigation gutters. Grid layouts are still blocks; stage B2 handles
them.
