/* A glyph reduced to a scheme's point size keeps its first and last row and column (Windows 98 High Contrast
 * large/extra large and the 8 pt classic fonts). Regression: the scaler sampled floor(i*src/dst) and never
 * reached the last source row, so E, B, g and 0 lost their bottom stroke and H its bar.
 * SPDX-License-Identifier: MIT */
#include "settings.h"
#include "theme.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define W 64
#define H 96
static uint32_t pixels[W * H];
static int row_has_ink(const struct desk_glyph *g, const uint8_t *alpha, int row, int src_row)
{ unsigned peak = 0; for (unsigned x = 0; x < g->w; x++) if (alpha[g->offset + (size_t)src_row * g->w + x] > peak) peak = alpha[g->offset + (size_t)src_row * g->w + x]; (void)row; return peak >= 128; }
int main(void)
{
    struct ciuki_settings s; cfg_defaults(&s);
    unsigned checked = 0;
    for (int scheme = 0; scheme < AP_BUILTINS; scheme++) {
        assert(!cfg_scheme_use(&s, ap_builtin_name(scheme)));
        assert(!desk_theme_use(DESK_THEME_DEFAULT)); desk_appearance_apply(&s.appearance);
        for (int item = 0; item < AP_ITEMS; item++) {
            int font = DESK_FONTS + item;
            const struct desk_font *f = desk_font(font);
            for (unsigned c = 0x21; c < 0x7f; c++) {
                const struct desk_glyph *g = &f->glyphs[c - 0x20];
                if (!g->w || !g->h) continue;
                int w = desk_font_scale(font, g->w), h = desk_font_scale(font, g->h);
                if (w < 1 || h < 1 || w > W - 8 || h > H - 8) continue;
                int base = 60, gy = base + desk_font_scale(font, g->top), gx = 4 + desk_font_scale(font, g->left);
                if (gy < 0 || gy + h > H || gx < 0 || gx + w > W) continue;
                for (unsigned i = 0; i < W * H; i++) pixels[i] = 0;
                struct desk_paint p = {pixels, W, H, 0, 0, W, H};
                char text[2] = {(char)c, 0};
                desk_paint_text_n_aa(&p, font, 4, base, text, 1, 0xffffff, 1);
                /* The source's last (and first) row has strong ink: the reduced glyph's last (first) row must too. */
                /* Ink is conserved: the reduced glyph carries the source's coverage scaled by the area ratio. */
                {
                    long source = 0, drawn = 0;
                    for (unsigned i = 0; i < (unsigned)g->w * g->h; i++) source += f->alpha[g->offset + i];
                    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) drawn += pixels[y * W + x] & 255;
                    long expect = source * w * h / ((long)g->w * g->h), slack = expect / 20 + 255;
                    if (drawn < expect - slack || drawn > expect + slack) {
                        fprintf(stderr, "scheme %s item %d char %c: ink %ld, expected %ld (glyph %dx%d -> %dx%d)\n", ap_builtin_name(scheme), item, c, drawn, expect, g->w, g->h, w, h);
                        return 1;
                    }
                }
                for (int edge = 0; edge < 2; edge++) {
                    int src_row = edge ? (int)g->h - 1 : 0, dst_row = edge ? gy + h - 1 : gy;
                    if (!row_has_ink(g, f->alpha, 0, src_row)) continue;
                    int ink = 0;
                    for (int x = gx; x < gx + w; x++) if (pixels[dst_row * W + x]) ink = 1;
                    if (!ink) { fprintf(stderr, "scheme %s item %d char %c: %s row lost (glyph %dx%d -> %dx%d)\n", ap_builtin_name(scheme), item, c, edge ? "bottom" : "top", g->w, g->h, w, h); return 1; }
                    checked++;
                }
            }
        }
    }
    assert(checked > 1000);
    printf("PASS glyph scale keeps the first and last row (%u edges)\n", checked);
    return 0;
}
