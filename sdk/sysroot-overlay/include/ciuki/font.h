/* SPDX-License-Identifier: MIT
 * Scalable, grey-AA TrueType fonts. Link with -lfont. Trusted font files only;
 * see docs/design/fonts-contract.md for the backend's trust requirements. */
#ifndef CIUKI_FONT_H
#define CIUKI_FONT_H
#include <stddef.h>
#include <stdint.h>
/* fx-nsresponsive round 2: 512 glyph bitmaps per face (was 128: one size of
 * Latin text in four subpixel phases did not fit, so every repaint of a
 * Wikipedia page rendered about 330 glyphs again); bytes still capped. */
#define CIUKI_FONT_CACHE_GLYPHS 512u
#define CIUKI_FONT_CACHE_BYTES (256u * 1024u)
#define CIUKI_FONT_NAME_MAX 128
struct ciuki_font_face;
/* OS/2 classification for font-folder matching. Zero PANOSE/family_class
 * means unavailable; selection uses OS/2 fsSelection bits. Without OS/2,
 * weight (400/700) and selection (italic bit 0, bold bit 5) use face flags. */
struct ciuki_font_classification {
    uint8_t panose[10];
    uint16_t family_class;
    uint16_t weight;
    uint16_t selection;
};
struct ciuki_font_metrics {
    int ascent, descent, line_gap;                 /* hhea, signed design units */
    unsigned units_per_em, glyph_count;
    int has_os2, typo_ascent, typo_descent, typo_line_gap;
    unsigned win_ascent, win_descent, weight, selection;
    char family[CIUKI_FONT_NAME_MAX], style[CIUKI_FONT_NAME_MAX];
};
struct ciuki_font_bitmap {
    unsigned width, height, stride;
    int left, top;                                /* relative to pen/baseline */
    int32_t advance;                              /* 26.6 pixels */
    uint8_t *coverage;
};
/* Scaled design metrics, signed 26.6 pixels, without whole-pixel rounding.
 * Hinted glyph advances remain in ciuki_font_bitmap.advance. */
struct ciuki_font_size_metrics {
    int32_t ascent, descent, line_gap, max_advance;
};
struct ciuki_font_cache_stats {
    unsigned glyphs;
    size_t bytes;
    uint64_t hits, misses, evictions;
};
/* Errors: -1 with errno. Face calls serialize with a per-face mutex.
 * close requires all callers to have stopped using the face. */
int ciuki_font_open(const char *path, struct ciuki_font_face **out);
void ciuki_font_close(struct ciuki_font_face *);
/* fx-browser2-webfonts: a face from memory (TrueType/OpenType, WOFF or
 * WOFF2; the bytes are copied). set_next chains a face, not owned, whose
 * glyphs serve code points the face lacks, before the system fallback list;
 * cycles are refused. */
int ciuki_font_open_memory(const void *data, size_t length, struct ciuki_font_face **out);
int ciuki_font_set_next(struct ciuki_font_face *, struct ciuki_font_face *next);
/* Path of the glyph fallback face (the DejaVu Sans list head) of a face from
 * memory; the default is /System/fonts/DejaVuSans.ttf. */
int ciuki_font_set_fallback_path(struct ciuki_font_face *, const char *path);
/* unicode-range (CSS Fonts 4 section 4.5): at most 64 inclusive code point
 * pairs; the face serves only those, 0 pairs means all. */
int ciuki_font_set_ranges(struct ciuki_font_face *, const uint32_t *pairs, unsigned count);
/* Declared OS/2 code-page ranges; missing/version-0 table returns ENOENT. */
int ciuki_font_codepages(struct ciuki_font_face *, uint32_t out[2]);
int ciuki_font_get_metrics(struct ciuki_font_face *, struct ciuki_font_metrics *);
int ciuki_font_get_classification(struct ciuki_font_face *, struct ciuki_font_classification *);
int ciuki_font_get_size_metrics(struct ciuki_font_face *, unsigned em_size, struct ciuki_font_size_metrics *);
int ciuki_font_lookup(struct ciuki_font_face *, uint32_t codepoint, unsigned *glyph);
int ciuki_font_hmetrics(struct ciuki_font_face *, unsigned glyph, int *advance, int *bearing);
/* em_size is 26.6 em pixels, 64..8192. The returned bitmap is an owned copy. */
int ciuki_font_raster(struct ciuki_font_face *, unsigned glyph, unsigned em_size, struct ciuki_font_bitmap *);
void ciuki_font_bitmap_free(struct ciuki_font_bitmap *);
/* UTF-8: explicit byte length, LTR single line, invalid bytes -> U+FFFD.
 * measure returns the same 26.6 advance as paint, including legacy kern. */
int ciuki_font_measure(struct ciuki_font_face *, unsigned em_size, const char *, size_t length, int32_t *advance);
/* Callback borrows cached coverage under the face lock; do not re-enter the
 * face or retain coverage. x/y are integer glyph top-left positions.
 * A nonzero callback return aborts painting and is propagated. */
typedef int (*ciuki_font_painter)(void *, int x, int y, const struct ciuki_font_bitmap *);
int ciuki_font_paint(struct ciuki_font_face *, unsigned em_size, const char *, size_t length,
                     int x, int baseline, ciuki_font_painter, void *, int32_t *advance);
/* Measure and paint with the unhinted linear advances (fractional 26.6 pixels) instead of the hinted advances rounded to
 * whole pixels; fallback and chained faces follow the face the text is run on. Off by default. */
int ciuki_font_set_linear_advance(struct ciuki_font_face *, int on);
/* ciuki_font_paint with the pen starting `origin` 26.6 pixels (|origin| <= 64 px) to the right of x: with linear advances
 * the glyphs are placed at quarter-pixel positions, so a text run keeps the fractional position the layout gave it. The
 * returned advance excludes the origin. Hinted faces ignore the fraction. */
int ciuki_font_paint_frac(struct ciuki_font_face *, unsigned em_size, const char *, size_t length,
                          int x, int origin, int baseline, ciuki_font_painter, void *, int32_t *advance);
int ciuki_font_cache_info(struct ciuki_font_face *, struct ciuki_font_cache_stats *);
void ciuki_font_cache_clear(struct ciuki_font_face *);
/* Progress hook for programs that keep their UI responsive in bounded slices:
 * when non-NULL, libfont calls it after every glyph it loads into a cache and
 * every 64 glyphs of a measured or painted run, with face locks held: the
 * callback must not call libfont. NULL (the default): no calls. Set it before
 * other threads use libfont. NetSurf uses it as a UI slice point: measuring a
 * long run of new glyphs is milliseconds of a Pentium III in one call. */
extern void (*ciuki_font_progress)(void);
#endif
