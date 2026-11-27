/* SPDX-License-Identifier: MIT
 * Include the renderer to exercise its private cache without a public test API. */
#include "../../../apps/desktop/theme.c"
#include "settings.h"
#include <assert.h>

static uint8_t source[255 * 255];
static uint32_t pixels[64 * 96];

/* Independent unit-grid oracle: each destination cell covers w*h microcells.
 * It does not use the production interval/overlap calculation. */
static unsigned reference(unsigned w, unsigned h, unsigned dw, unsigned dh, unsigned x, unsigned y)
{
    unsigned sum = 0;
    for (unsigned sy = 0; sy < h; sy++) for (unsigned sx = 0; sx < w; sx++)
        sum += source[((y * h + sy) / dh) * w + (x * w + sx) / dw];
    return (sum + w * h / 2) / (w * h);
}
int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    struct desk_glyph g = {0};
    struct desk_font f = {.glyphs = &g, .alpha = source};
    unsigned checked = 0;
    for (unsigned w = 1; w <= 11; w++) for (unsigned h = 1; h <= 11; h++) {
        g.w = w; g.h = h;
        for (unsigned k = 0; k < w * h; k++) source[k] = (uint8_t)(k * 73 + w * 31 + h * 17);
        for (unsigned dw = 1; dw <= 13; dw++) for (unsigned dh = 1; dh <= 13; dh++) {
            /* Synthetic sources change in this test; production faces are immutable. */
            glyph_cache_count = glyph_cache_used = 0;
            const uint8_t *bits = scaled_glyph(&f, &g, dw, dh);
            assert(bits);
            for (unsigned y = 0; y < dh; y++) for (unsigned x = 0; x < dw; x++) {
                assert(bits[y * dw + x] == reference(w, h, dw, dh, x, y)); checked++;
            }
            unsigned count = glyph_cache_count, used = glyph_cache_used;
            assert(scaled_glyph(&f, &g, dw, dh) == bits);
            assert(count == glyph_cache_count && used == glyph_cache_used);
        }
    }
    g.w = g.h = 255; memset(source, 255, sizeof(source));
    glyph_cache_count = glyph_cache_used = 0;
    const uint8_t *bits = scaled_glyph(&f, &g, 1, 1);
    assert(bits && bits[0] == 255);   /* maximum sum: 255*255*255, no overflow */
    glyph_cache_bits[0] = 17;
    assert(scaled_glyph(&f, &g, 1, 1)[0] == 17);   /* a hit reads stored coverage, never recomputes it */
    glyph_cache_bits[0] = 255;
    bits = scaled_glyph(&f, &g, 256, 256);
    assert(bits && bits[0] == 255 && bits[65535] == 255 && glyph_cache_used == GLYPH_CACHE_BYTES);
    bits = scaled_glyph(&f, &g, 2, 2);
    assert(bits && glyph_cache_count == 1 && glyph_cache_used == 4);   /* byte-budget eviction */
    for (unsigned n = 1; n <= GLYPH_CACHE_SLOTS + 1; n++) {
        assert(scaled_glyph(&f, &g, n, 1));
        assert(glyph_cache_count <= GLYPH_CACHE_SLOTS && glyph_cache_used <= GLYPH_CACHE_BYTES);
    }
    assert(glyph_cache_count == 2);   /* key-budget eviction */
    assert(!scaled_glyph(&f, &g, 257, 1));
    assert(scaled_glyph_alpha(NULL, source, 255, 255, 257, 1, 256, 0) == 255);

    /* Face/glyph/size keys remain distinct; colour, AA and clipping do not create new coverage. */
    glyph_cache_count = glyph_cache_used = 0;
    struct ciuki_settings cfg; cfg_defaults(&cfg);
    cfg.appearance.item[AP_MENU].points = 18;
    desk_appearance_apply(&cfg.appearance);
    struct desk_paint p = {pixels, 64, 96, 0, 0, 64, 96};
    int font = DESK_FONTS + AP_MENU;
    desk_paint_text_n_aa(&p, font, 4, 60, "H", 1, 0xffffff, 1);
    assert(glyph_cache_count == 1);
    unsigned used = glyph_cache_used;
    desk_paint_text_n_aa(&p, font, 4, 60, "H", 1, 0x123456, 0);
    p.cx = 6; p.cw = 3;
    desk_paint_text_n_aa(&p, font, 4, 60, "H", 1, 0xff00ff, 1);
    assert(glyph_cache_count == 1 && glyph_cache_used == used);
    const struct desk_font *face = desk_font(font);
    const struct desk_glyph *letter = &face->glyphs['H' - 0x20];
    unsigned dw = desk_font_scale(font, letter->w), dh = desk_font_scale(font, letter->h);
    assert(scaled_glyph(face, letter, dw + 1, dh));
    assert(scaled_glyph(face, &face->glyphs['E' - 0x20], dw, dh));
    const struct desk_font *bold = &desk_fonts[DESK_FONT_BOLD];
    assert(scaled_glyph(bold, &bold->glyphs['H' - 0x20], dw, dh));
    assert(glyph_cache_count == 4);
    printf("PASS glyph cache: %u oracle pixels, 32-bit maximum, reuse, keys, eviction, oversize, colour/AA/clip\n", checked);
    return 0;
}
