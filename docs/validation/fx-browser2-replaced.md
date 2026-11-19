# fx-browser2-replaced: images, aspect ratio, inline SVG

Directive: [fx-browser2-replaced](../directives/fx-browser2-replaced.md), stage B3 of
[fx-browser2](../directives/fx-browser2.md).

* Patch `sdk/netsurf/patches/0037-fx-browser2-replaced.patch`, applied after 0036
  grid.
* Port change in `sdk/netsurf/port/chrome.c`: 96 dpi and a 16 px medium font.

## Why

On the target site:

* Project covers and the hero photo use `aspect-ratio`, `object-fit` and
  `object-position`, 15, 12 and 7 times.
* Images are `<picture>` elements with an AVIF `<source>`, then WebP, then a JPEG
  `<img>` fallback, all with `srcset`/`sizes`. NetSurf 3.11 loaded the fallback
  `src`: a 1920-pixel JPEG for a 300-pixel slot.
* The brand logo is an inline `<svg>`, which NetSurf drew nothing for.
* `<source>` was not a void element in libhubbub, so the `<img>` became a child of
  the preceding `<source>`.
* NetSurf lays out at 90 dpi. A 1024-pixel window was therefore 1092 CSS px wide,
  and the site's `(max-width: 1050px)` layouts never applied.

## Sources

* [CSS Box Sizing 4, aspect-ratio](https://www.w3.org/TR/css-sizing-4/#aspect-ratio)
  (5.1, 5.2) and [CSS Box Sizing 3 5.2.2](https://www.w3.org/TR/css-sizing-3/#min-content-zero)
  (compressible replaced elements).
* [CSS Images 3](https://www.w3.org/TR/css-images-3/#the-object-fit),
  object-fit 5.5 and object-position 5.6.
* [HTML LS 4.8.4.3, selecting an image source](https://html.spec.whatwg.org/multipage/images.html#selecting-an-image-source);
  [13.2.6.4.7, "param, source, track"](https://html.spec.whatwg.org/multipage/parsing.html#parsing-main-inbody);
  [4.8.16 SVG](https://html.spec.whatwg.org/multipage/embedded-content-other.html#svg-0).
* [SVG 2 8.2](https://www.w3.org/TR/SVG2/coords.html#SizingSVGInCSS): intrinsic
  size and ratio from `viewBox`.
* [CSS Flexbox 1 8.1](https://www.w3.org/TR/css-flexbox-1/#auto-margins): auto
  margins in the cross axis.
* [CSS Values 4 6.2](https://www.w3.org/TR/css-values-4/#reference-pixel): the
  reference pixel. Current browsers map 1 CSS px to 1 device pixel at 100 % zoom.

## Decisions

1. **Storage.** `aspect-ratio`, `object-fit` and `object-position` use the
   deferred-path field mechanism of B2: the `ciuki_grid` private fields, now 19.
   No libcss bytecode or generator properties were added.
2. **Aspect ratio.**
   * It is applied when the width is known: in `layout_find_dimensions` for definite
     widths, and after `layout_solve_width` for auto widths.
   * `box-sizing: border-box` applies it to the border box.
   * A given `<ratio>` without `auto` replaces an image's natural ratio.
   * A height that comes from the ratio is definite for children with percentage
     heights (5.2).
3. **object-fit** is drawn in `redraw.c`. The object is placed with its fitted size
   and position and clipped to the content box. `fill` keeps the old path.
4. **Image source selection.**
   * Supported types: PNG, JPEG, GIF, BMP, WebP, SVG and ICO. AVIF and JPEG XL
     sources are skipped.
   * `media` and `sizes` conditions of the forms `(min-width|max-width: L)`
     joined by `and` are evaluated.
   * `sizes` lengths may be px, em, rem, vw, or a `calc()` sum of these.
   * The candidate chosen is the smallest width descriptor that covers the slot,
     at density 1.
   * The parser's speculative fetch in `dom_event.c` makes the same choice, so
     the fallback `src` is never downloaded as well.
5. **Inline SVG.** The subtree is serialised (bounded to 256 KiB) and fetched as a
   `data:image/svg+xml` object. libsvgtiny then draws it, and layout treats it as
   an ordinary replaced element. When `width`/`height` are missing, the `viewBox`
   gives the natural size and ratio. The site logo's `clip-path` is not supported
   by libsvgtiny; it draws the unclipped shape, which on this logo is identical.
6. **libhubbub.** `source` and `track` are void elements, as in the HTML parsing
   algorithm. The 2008-era tree builder predates them.
7. **96 dpi.** A 1024-pixel window is now 1024 CSS px, as in Firefox and Chrome.
   The Internet Options font sizes are rescaled so that the screen sizes do not
   change: medium is 12 pt, which is 16 px.
8. **Stack frames.** The `grid-template-areas` buffer moved to the heap. The SDK
   compiler flags stack frames over 4 KiB.
9. **Not done here.** `filter`, `transform`, `border-radius` and `box-shadow` are
   stage B5. Downloadable fonts are stage B4.

## Tests

`tests/host/netsurf/test_browser2.py`, class `ReplacedTests`, renders
`fixtures/browser2-replaced.html` at 640×900 with solid-colour PNGs that the test
writes. It checks:

* `aspect-ratio`, plain and with `border-box`;
* `object-fit: contain`, centred;
* `object-fit: cover` with `object-position`, clipped;
* `<picture>`: the AVIF source is skipped, the PNG source is used and the fallback
  `src` is not;
* `srcset` with `sizes: 50px`, which takes the 100w candidate;
* an inline SVG with `width`/`height` attributes and one with only a `viewBox`
  sized by CSS;
* a 100 % height inside an `aspect-ratio` box;
* a column-flex child with `margin: 0 auto`.

Every check fails before the patch.
