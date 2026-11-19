# fx-browser2-webfonts: downloadable fonts

Directive: [fx-browser2-webfonts](../directives/fx-browser2-webfonts.md), stage B4 of
[fx-browser2](../directives/fx-browser2.md).

* Patch: `sdk/netsurf/patches/0038-fx-browser2-webfonts.patch` (libcss and NetSurf).
* SDK changes:
  * `sdk/freetype` (build recipe, `ciuki_ftoption.h`, `ciuki_ftmodule.h`);
  * `sdk/libfont/font.c` and `sdk/sysroot-overlay/include/ciuki/font.h`;
  * `sdk/build_sdk.py`;
  * `third_party/brotli`.
* Port changes: `sdk/netsurf/port/font.c` and `webfont.h`.

## Why

The target site sets all of its text in IBM Plex Sans, Sans Condensed and Mono. It
declares them in 30 `@font-face` rules, all WOFF2, split into Latin1/Latin2/Latin3/Pi
subsets with `unicode-range`. NetSurf 3.11 parses `@font-face` but never fetches a
face, so CiukiOS drew everything in Liberation Sans:

* the condensed headings wrapped word by word (`max-width: 16ch`);
* arrows such as U+2197 came out as tofu.

## Sources

* [CSS Fonts 4, section 4](https://www.w3.org/TR/css-fonts-4/#font-face-rule):
  `@font-face`, `src` with `format()` hints, and fallback to the next source on
  failure (4.3).
* [CSS Fonts 4, section 5.2](https://www.w3.org/TR/css-fonts-4/#font-matching-algorithm):
  family list order, style before weight, nearest weight.
* [WOFF 1.0](https://www.w3.org/TR/WOFF/) and [WOFF 2.0](https://www.w3.org/TR/WOFF2/).
* FreeType 2.13.3:
  * `src/sfnt/sfwoff.c` (with `src/gzip`) and `src/sfnt/sfwoff2.c`, enabled by
    `FT_CONFIG_OPTION_USE_ZLIB` and `FT_CONFIG_OPTION_USE_BROTLI` (`include/freetype/config/ftoption.h`);
  * `FT_Load_Sfnt_Table` with tag 0 returns the whole font, for a WOFF2 the
    reconstructed sfnt.
* [Google Brotli 1.2.1](https://github.com/google/brotli), MIT. The archive's
  SHA-256 is recorded in `third_party/brotli/README.ciuki`.

## Decisions

1. **Port the upstream decoders.** FreeType's own WOFF and WOFF2 support is used,
   with Brotli's reference decoder. No font decoder is written for CiukiOS. Both
   are plain C without SIMD and suit i686 without SSE2.
2. **libfont works on sfnt bytes.**
   * It reads OS/2 and name itself, so `ciuki_font_open_memory()` first expands a
     WOFF or WOFF2 face to its sfnt.
   * `ciuki_font_set_next()` chains faces of one family, weight and style. A code
     point missing from the first face is looked up along the chain before the
     system fallback list. This is how the `unicode-range` subsets of a family
     serve one text run.
   * `unicode-range` ([CSS Fonts 4 section 4.5](https://www.w3.org/TR/css-fonts-4/#unicode-range-desc))
     is parsed by libcss (`css_font_face_unicode_ranges()`, comma lists of `U+X`,
     `U+X-Y` and `U+XX??`, at most 64 ranges, invalid lists drop the descriptor).
     `ciuki_font_set_ranges()` gives each face its ranges, and a face serves only
     the code points inside them. The text of a run is split per code point
     between the faces of the chain in rule order; a code point that no face of
     the family covers goes to the system fallback list (DejaVu Sans).
   * Deviation: a code point outside every range falls to the system fallback list
     and not to the next family of `font-family`, because NetSurf lays out one
     font per text run.
3. **Fetching.**
   * `content/handlers/html/webfont.c` starts when the stylesheets are complete,
     just before box construction.
   * It walks every `@font-face` rule of every sheet, including `@media` blocks and
     imports. libcss gains `css_stylesheet_font_faces()` and the `woff2` format
     hint.
   * Each face's usable sources (woff2, woff, truetype/opentype, or no hint
     except `.eot`/`.svg`) are tried in order through the low-level cache.
   * A pending face counts as an active fetch of the document, exactly like an
     object. When the last one arrives, the document is reformatted. This is
     `font-display: block` behaviour, bounded by the fetchers' timeouts.
4. **Selection.** For each box, `port/font.c` takes the first family in its
   `font-family` list that has a registered face. A matching style wins over
   weight, then the nearest weight; for requested weights above 500 the heavier
   face wins a tie. Otherwise the Liberation system faces are used as before.
5. **Bounds.**
   * 64 faces per document and 64 per process;
   * 6 MiB of font bytes per process;
   * identical face bytes with identical ranges registered once;
   * all faces of the stylesheets are fetched (30 on the target site, about 0.5 MiB),
     not only those whose range is used. Browsers fetch lazily; the bounds above
     keep this within budget;
   * faces are kept for later pages of the same site in that window process.
6. **SDK impact.** The target NetSurf links the SDK's `libfont.a` and
   `libfreetype.a`, so the SDK must be rebuilt (`sdk/build_sdk.py`) after this
   stage is merged. Until then the target NetSurf link fails because
   `ciuki_font_open_memory` is missing. The host build compiles both from the
   tree.

## Tests

`tests/host/netsurf/test_browser2.py`, class `WebFontTests`, with the real host
NetSurf:

* `test_truetype_face`: a TrueType `@font-face` (the repository's Liberation Mono)
  renders `iiiii` and `WWWWW` with equal widths.
* `test_woff2_face`: the same face as WOFF2, made at test time with the host's
  `woff2_compress`. It also covers `font-display` (parsed and ignored; the
  face blocks until fetched or failed) and the fallback from a missing first source to the next one.
* `test_woff1_face`: a WOFF 1.0 file (zlib tables) built by the test.
* `test_unicode_range`: upper case from a monospace face, lower case and digits
  from a proportional one; the same page without ranges is served by the first
  face only.
* `test_symbol_fallback`: U+2197, which neither Liberation Mono nor the page's
  face has, is drawn from DejaVu Sans, not as the `.notdef` box.
* `test_fallback_without_face`: a missing family falls back to the proportional
  system face.
