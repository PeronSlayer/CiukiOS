# fx-browser2-visual: visual CSS

Directive: [fx-browser2-visual](../directives/fx-browser2-visual.md), stage B5 of
[fx-browser2](../directives/fx-browser2.md).

* Patch: `sdk/netsurf/patches/0039-fx-browser2-visual.patch` (libcss and NetSurf).
* Port files: `sdk/netsurf/port/effects.c`, `effects.h` (raster effects),
  `chrome.c` (`--ciuki-capture-scroll=N`, host tests only), `build.py`.
* Tests: `tests/host/netsurf/test_browser2.py` (`VisualTests`, `EffectsUnitTests`) and
  `tests/host/netsurf/effects_test.c`.

## Why

The target site uses `border-radius: 50%` (status dots, the video play button),
`box-shadow` (hard offsets on the detail media), `translate`/`transform` (reveal
animation, skip link, hover zoom), `filter: grayscale()` and `saturate()/contrast()`
on its photographs, `opacity`, a `position: sticky` header, `display: contents` and
`text-wrap: balance` on 16 headings. NetSurf 3.11 parses none of them (libcss has no
parser for most, `position: sticky` is parsed but laid out as static) and its plotters
have no alpha, clip-shape or offscreen primitives.

## Sources

* [CSS Backgrounds 3](https://www.w3.org/TR/css-backgrounds-3/): `border-radius`
  (5.1-5.3, shorthand expansion), radius scaling (5.5), `box-shadow` (7.1; the
  shadow's blur radius B is a Gaussian of standard deviation B/2, section 7.1.2, drawn
  only outside the border box).
* [CSS Transforms 1](https://www.w3.org/TR/css-transforms-1/) and
  [2](https://www.w3.org/TR/css-transforms-2/): functions and the individual
  `translate`, `rotate`, `scale` properties; the transform matrix is
  `T(origin) * translate * rotate * scale * transform * T(-origin)` on the border box
  (section 4, "current transformation matrix").
* [Filter Effects 1](https://www.w3.org/TR/filter-effects-1/#filter-functions) (5):
  the matrices of `grayscale()`, `sepia()`, `saturate()`, `hue-rotate()` and the
  transfer functions of `contrast()`, `brightness()`, `invert()`, `opacity()`.
  Gaussian approximation by three box blurs: feGaussianBlur, same document.
* [CSS Color 4](https://www.w3.org/TR/css-color-4/#transparency) (3.2): `opacity` is a
  group opacity.
* [CSS Positioned Layout 3, 3.4](https://www.w3.org/TR/css-position-3/#sticky-pos):
  sticky positioning.
* [CSS Display 3, 2.5](https://www.w3.org/TR/css-display-3/#box-generation):
  `display: contents`.
* [CSS Text 4, text-wrap](https://www.w3.org/TR/css-text-4/#text-wrap): `balance`.
* Firefox's behaviour for the line limit of `balance` (10 lines): Gecko
  `layout/generic/nsTextFrame.cpp` and the MDN page `text-wrap`.

## Decisions

1. **Properties are stored like the grid ones.** The new properties go through the
   deferred-declaration path of stage B2 (so `var()` works) into private computed
   fields that hold interned immutable records (`css_computed_border_radius()`,
   `css_computed_box_shadow()`, `css_computed_transform()`, `css_computed_translate()`,
   `css_computed_rotate()`, `css_computed_scale()`, `css_computed_transform_origin()`,
   `css_computed_filter()`, `css_computed_text_wrap()` in
   `include/libcss/visual.h`). Records are bounded (4 shadows, 8 transform functions,
   4 filters, 64 interned records of the shared store of at most 8192).
   `ciuki_grid[]` grew from 19 to 31 fields (limit 32, the inherit mask).
   Lengths keep their unit (`calc()` included) and are resolved against the border box
   when painted.
2. **Offscreen layers, painted twice.** A box with `opacity < 1`, a transform that is
   not the identity, a filter, or a rounded clip is painted by the ordinary redraw into
   an offscreen layer. The layer is painted twice, over black and over white; its alpha
   is then `1 - (P_w - P_b)/255` and its premultiplied colour `P_b`
   (`port/effects.h`). Every plotter operation (text, bitmaps, polygons, nested
   layers) composes inside the layer as it does on the page, and libnsfb needs no alpha
   support. The cost is two paints of the subtree, so:
   * layers are used only for boxes that need them;
   * at most two layers nest;
   * a layer is 2 x w x h x 4 bytes, w and h at most 4096 and 2 Mpixels, charged to the
     decoded-image ledger (`image_memory.h`);
   * when a layer is refused (ledger, size, page zoom, a 16/24 bit target) the box is
     painted without its effect.
3. **Composition.** `fx_composite_layer()` maps the layer through the matrix by inverse
   sampling, bilinear except for an exact integer translation, multiplies the alpha by
   the rounded mask coverage and the opacity, applies the filter functions to the
   straight colour in sRGB, and blends on the target. The plot table gains `layer`
   and `shadow`; the knockout code flushes its queue around them.
4. **Rounded corners.** Anti-aliased with a first-order signed distance. A box with
   a radius and `overflow: visible` paints only its background and borders in the
   mask layer and its content afterwards, so overflow is not clipped. With
   `overflow` other than visible, or a replaced element, the whole box is masked.
   Deviations:
   * content is clipped by the outer radius, not by the inner one (a border-width
     difference);
   * a box with a radius, shadows and a group effect drops the mask, so that the
     shadow is not clipped.
5. **Shadows.** Outer shadows only, offset and spread honoured, painted outside the
   border box. `inset` is parsed and not drawn. The blur mask is bounded to the clip
   plus the blur reach (4 Mpixels) and returns "no shadow" on shortage.
6. **Transforms.** The layer holds the untransformed box. The descendant bounding
   box of a box is extended in layout (`html_fx_extend_bbox()`) by the transformed
   border box and the shadow reach, so ancestors do not clip them. Hit testing follows
   pure translations (and stuck sticky boxes) through `box->fx_dx/fx_dy`; for scale,
   rotation and skew the untransformed box is hit. 3D transforms and `perspective` are
   invalid.
7. **Sticky.** Only `top` and only the vertical axis. A stuck box is painted after the
   whole page (it is above its siblings, as `z-index` would put it), shifted by
   `max(0, scroll + top - box top)` and limited to its parent's padding box. The
   framebuffer front end repaints instead of panning for such pages
   (`html_fx_has_sticky()`).
8. **display: contents.** `CSS_DISPLAY_CONTENTS` makes no box; the children attach to the
   nearest ancestor box, exactly as the existing walk handles a `display: none`
   ancestor. Deviation: the children inherit from that ancestor box and not from the
   contents element.
9. **text-wrap: balance.** After normal layout of a block with 2 to 10 lines of plain
   text (no floats, inline blocks, objects, form controls), the narrowest width that
   keeps the line count is found by bisection (about 10 layouts) and the lines are laid
   out again at that width. Deviations:
   * `text-wrap` is not inherited by this implementation (the site sets it on the
     headings themselves);
   * `pretty` and `stable` behave as `wrap`.
10. **Not done.** `inset` shadows, `backdrop-filter`, `mix-blend-mode`, `clip-path`,
    `drop-shadow()` and `blur()` filter rendering (`blur()` is parsed and ignored),
    `position: sticky` for `bottom`/`left`/`right`, hit testing through scale/rotate,
    layers at page zoom other than 100 %.

## Tests

`VisualTests` renders small pages with the real host NetSurf and checks pixels:

* `border-radius` cuts the corners and keeps the straight edge;
* `overflow: hidden` with a radius clips a child to the circle;
* hard and blurred `box-shadow` (offset, behind the box, nothing inside it);
* `opacity: .5` on red over white gives (255, 128, 128);
* translate, scale about a given origin and rotate(90deg) place the box, including
  above its layout position (ancestors do not clip it);
* `filter: grayscale(1)`;
* `display: contents` (no box for the element; both children are flex items);
* `text-wrap: balance` keeps the line count and narrows the widest line (271 px to
  231 px on the fixture);
* `position: sticky` unscrolled, stuck after a 500 px scroll (on top of the page),
  and pushed out with its containing block.

`EffectsUnitTests` builds `effects_test.c` with `-fsanitize=address,undefined` and
checks rounded coverage (a circle of radius 10 has area 314.1), shadow sums, alpha
recovery from the two passes, grayscale and invert values, a 90 degree rotation, the
mask, a singular matrix and the area bound.
