/* fx-ciukigram2: per-application text size. DESK_FONT_ZOOMED + id draws font id
 * `id` at the process's text zoom; plain ids keep the system size; a zoomed size
 * equal to a sibling atlas (Inter 12 at 110 % = Inter 13) draws that atlas.
 * SPDX-License-Identifier: MIT */
#include "settings.h"
#include "theme.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define W 96
#define H 64
static uint32_t pixels[W * H];
static int ink_height(int font, const char *s)
{
    for (unsigned i = 0; i < W * H; i++) pixels[i] = 0;
    struct desk_paint p = {pixels, W, H, 0, 0, W, H};
    desk_paint_text_n_aa(&p, font, 4, 48, s, (size_t)-1, 0xffffff, 1);
    int top = -1, bottom = -1;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if ((pixels[y * W + x] & 255) >= 128) { if (top < 0) top = y; bottom = y; }
    return top < 0 ? 0 : bottom - top + 1;
}
int main(void)
{
    unsigned checks = 0;
    assert(!desk_theme_use(DESK_THEME_DEFAULT));
    assert(desk_text_zoom() == 100);
    for (int id = 0; id < DESK_FONTS + AP_ITEMS; id++) { assert(desk_font_zoomed(id) == id); checks++; }
    /* The bounds: 50..200 percent. */
    desk_text_zoom_set(10); assert(desk_text_zoom() == 50);
    desk_text_zoom_set(999); assert(desk_text_zoom() == 200);
    checks += 2;
    /* 110 %: Inter 12 becomes the Inter 13 atlas, drawn unscaled; SemiBold 12 the Bold 13. */
    desk_text_zoom_set(110);
    int ui = desk_font_zoomed(DESK_FONT_UI), bold = desk_font_zoomed(DESK_FONT_BOLD);
    assert(ui == DESK_FONT_ZOOMED + DESK_FONT_UI && bold == DESK_FONT_ZOOMED + DESK_FONT_BOLD);
    assert(desk_font(ui) == desk_font(DESK_FONT_LABEL) && desk_font(bold) == desk_font(DESK_FONT_TITLE));
    assert(desk_font_scale(ui, 10) == 10 && desk_font_line(ui) == desk_font_line(DESK_FONT_LABEL));
    assert(desk_text_measure(ui, "Ciuki") == desk_text_measure(DESK_FONT_LABEL, "Ciuki"));
    checks += 4;
    /* Plain ids are not affected by the zoom. */
    assert(desk_font_scale(DESK_FONT_UI, 12) == 12 && desk_font(DESK_FONT_UI)->size == 12);
    assert(desk_text_measure(DESK_FONT_UI, "Ciuki") != desk_text_measure(ui, "Ciuki"));
    checks += 2;
    /* 150 %: resampled from the 12 px atlas; metrics and ink grow by half. */
    desk_text_zoom_set(150);
    assert(desk_font(ui) == desk_font(DESK_FONT_UI));
    assert(desk_font_scale(ui, 12) == 18 && desk_font_scale(ui, -8) == -12);
    assert(desk_font_line(ui) == (desk_font_line(DESK_FONT_UI) * 3 + 1) / 2);
    int plain = ink_height(DESK_FONT_UI, "H"), zoomed = ink_height(ui, "H");
    assert(plain > 0 && zoomed * 2 >= plain * 3 - 2 && zoomed * 2 <= plain * 3 + 2);
    int wide = desk_text_measure(ui, "Classic computing"), narrow = desk_text_measure(DESK_FONT_UI, "Classic computing");
    assert(wide * 10 >= narrow * 14 && wide * 10 <= narrow * 16);
    checks += 5;
    /* Appearance item ids zoom on top of the scheme's point size. */
    struct ciuki_settings s; cfg_defaults(&s);
    for (int scheme = 0; scheme < AP_BUILTINS; scheme++) {
        assert(!cfg_scheme_use(&s, ap_builtin_name(scheme)));
        assert(!desk_theme_use(DESK_THEME_DEFAULT)); desk_appearance_apply(&s.appearance);
        for (int item = 0; item < AP_ITEMS; item++) {
            int font = DESK_FONTS + item, z = desk_font_zoomed(font);
            assert(z == DESK_FONT_ZOOMED + font);
            desk_text_zoom_set(100);
            int line = desk_font_line(font), zline = desk_font_line(z), m = desk_text_measure(font, "Woof"), zm = desk_text_measure(z, "Woof");
            assert(zline >= line - 1 && zline <= line + 1 && zm >= m - 4 && zm <= m + 4);   /* nearest atlas at most */
            desk_text_zoom_set(150);
            zline = desk_font_line(z);
            assert(zline * 2 >= line * 3 - 3 && zline * 2 <= line * 3 + 3);
            assert(desk_font_line(font) == line);
            checks += 3;
        }
    }
    desk_text_zoom_set(100);
    printf("PASS text zoom: per-process size, sibling atlases, plain ids unchanged, appearance items (%u checks)\n", checks);
    return 0;
}
