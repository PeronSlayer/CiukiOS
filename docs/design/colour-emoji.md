# Colour emoji in UI text

The fx-emoji directive selects Twemoji 16.0.1 graphics (CC-BY 4.0) and CLDR
46 English/Italian annotations (Unicode licence). No upstream JavaScript is
executed. The SVGs are resized at build time; attribution identifies this
conversion. The approved Ciuki portrait and system icon family are unchanged.

Primary sources consulted before implementation:

- [Twemoji 16.0.1](https://github.com/jdecked/twemoji/tree/v16.0.1), including
  its MIT code licence and CC-BY graphics licence.
- [UTS #51 version 16.0](https://www.unicode.org/reports/tr51/tr51-27.html), especially presentation
  selectors, modifiers, ZWJ, regional-indicator flags and tag sequences.
- [Unicode 16.0 emoji keyboard/display test data](https://www.unicode.org/Public/emoji/16.0/emoji-test.txt).
- [UAX #29](https://www.unicode.org/reports/tr29/): emoji grapheme boundaries
  use Extend/ZWJ attachment, extended-pictographic ZWJ chaining and RI pairs.
- [CLDR 46 annotations](https://github.com/unicode-org/cldr/tree/release-46/common/annotations)
  and annotationsDerived: tts names and search keywords in en/it.

Repository inspection found separate scalar loops in theme.c, draw.c,
widgets.c and textarea.c. They must share emoji cluster boundaries. Counts in
the UI text measurement/fit/drawing APIs are display clusters; UTF-8 byte
offsets remain the edit-control storage format. Non-emoji text retains its
existing scalar behavior; this is not a general script shaping engine.

VS15 requests text; VS16 requests emoji. Bare text-default emoji characters
retain the text font. Missing combinations consume their whole emoji cluster
and use the first available base emoji. Unsupported bases use the existing
text-font replacement. An atlas load failure retains exactly the measured
emoji advance and paints one replacement, without retries each frame.

The compiled index supports lookup and picker metadata without disk access.
Only painting an actual emoji opens an atlas, at most once per size per
process. Three build-time sizes (16/20/24) cover normal UI metrics; larger DPI
uses the 24-pixel atlas with integer resampling to the actual font line size.
At 48 DPI the normal 16 px emoji becomes 8 px; 120/144 DPI use 20/24 px.
The legacy 6x13 fixed-cell textarea uses two cells and a 12 px emoji; a
scalable textarea adapter uses its line height and bypasses the text font
for emoji. The low-level scalar font API (ciuki_font_*) remains a font
engine; the UI supplies colour fallback and cluster layout above it.
Atlases use lossless RGBA runs and a bounded offset table. No PNG/SVG decoder
is linked into the UI. Atlas validation rejects truncated or malformed data
without introducing a panic path.
