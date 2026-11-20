/* SPDX-License-Identifier: MIT
 * fx-area-shell / filesperf3: the libdeskui glyph cache (draw.c) writes exactly
 * the pixels the per-pixel glyph path wrote. Every built-in face, smoothed and
 * unsmoothed text (both theme kinds), every printable ASCII character and a
 * few Latin-1/emoji strings are drawn twice -- cache off (the pre-cache path,
 * du_glyph_cache_enabled = 0), cache on -- over solid, two-colour, gradient and
 * noise backgrounds with clips that cut glyphs at every edge, and the canvases
 * are compared byte for byte. Every glyph of the 7 built-in faces in both modes
 * (about 1,000) fits the cache, so it is never emptied here. Finally the host
 * time of drawing a Files Details page (40 rows x 4 columns) is printed both
 * ways (a figure only in an optimised build; the harness uses sanitizers). */
#include "deskui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern int du_glyph_cache_enabled;
void du_glyph_cache_stats(unsigned long *hits, unsigned long *misses, unsigned long *resets);

enum { W = 320, H = 64 };
static uint32_t base[W * H], on[W * H], off[W * H];
static unsigned long compared, differing;

static void background(unsigned kind, unsigned seed)
{
    uint32_t s = seed * 2654435761u + 1;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        uint32_t v;
        switch (kind) {
        case 0: v = 0xffffffu; break;                                   /* window */
        case 1: v = 0x31639cu; break;                                   /* selection */
        case 2: v = (x / 7 + y / 5) & 1 ? 0xddddddu : 0x000080u; break; /* two colours */
        case 3: v = (uint32_t)(x * 255 / W) << 16 | (uint32_t)(y * 255 / H) << 8 | 0x40u; break;   /* gradient */
        default: s = s * 1103515245u + 12345u; v = s >> 8; break;      /* noise */
        }
        base[y * W + x] = v | (kind == 4 && (x & 3) == 0 ? 0xff000000u : 0);   /* some pixels carry alpha bits */
    }
}
static void draw(uint32_t *pixels, int enabled, int font, const char *text, uint32_t ink, struct du_rect clip, int x, int y)
{
    memcpy(pixels, base, sizeof(base));
    struct du_canvas c = {pixels, W, H, clip};
    du_glyph_cache_enabled = enabled;
    du_text_font(&c, font, x, y, text, ink);
    du_glyph_cache_enabled = 1;
}
static void same(int font, const char *text, uint32_t ink, struct du_rect clip, int x, int y)
{
    draw(off, 0, font, text, ink, clip, x, y);
    draw(on, 1, font, text, ink, clip, x, y);
    compared++;
    if (memcmp(on, off, sizeof(on))) {
        differing++;
        for (int i = 0; i < W * H; i++) if (on[i] != off[i]) {
            fprintf(stderr, "DIFF font=%d text='%s' ink=%06x clip=%d,%d,%d,%d at %d,%d: cache %08x per-pixel %08x\n",
                    font, text, ink, clip.x, clip.y, clip.w, clip.h, i % W, i / W, on[i], off[i]);
            break;
        }
    }
}
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

int main(void)
{
    char ascii[96]; for (int i = 0; i < 95; i++) ascii[i] = (char)(' ' + i); ascii[95] = 0;
    const char *const texts[] = {ascii, "mfc42.dll", "Application Extension", "11/20/2026 3:57 AM", "1,103 KB",
        "Caf\xc3\xa9 \xc3\x80 la carte", "Letter 04.doc \xe2\x80\xa6", "a\xf0\x9f\x98\x80z #1", "WWWWMMMM||||", "gjpqy_,;"};
    static const uint32_t inks[] = {0x111111u, 0xffffffu, 0x8a8a8au, 0xff31639cu};
    /* Both glyph modes of text_font_rows: the built-in themes smooth text; an unsmoothed copy of the
     * first one covers the binary (alpha >= 104) mode. */
    static struct desk_theme mono;
    mono = *desk_theme_at(0); mono.text_aa = 0;
    const unsigned theme_count = 2;
    for (unsigned th = 0; th < theme_count; th++) {
        desk_theme = th ? &mono : desk_theme_at(0);
        assert(desk_theme->text_aa == !th);
        for (int font = 0; font < DESK_FONTS; font++)
            for (unsigned k = 0; k < sizeof(texts) / sizeof(*texts); k++)
                for (unsigned bg = 0; bg < 5; bg++) {
                    background(bg, k * 7 + (unsigned)font);
                    for (unsigned i = 0; i < sizeof(inks) / sizeof(*inks); i++) {
                        same(font, texts[k], inks[i], (struct du_rect){0, 0, W, H}, 3, 20);
                        /* Clips cutting the glyph boxes on every side, and pens outside the canvas. */
                        for (int cut = 0; cut < 7; cut++) {
                            same(font, texts[k], inks[i], (struct du_rect){5 + cut, 22 + cut, 40 + 13 * cut, 3 + cut}, 1 - cut, 18 + cut);
                            same(font, texts[k], inks[i], (struct du_rect){0, 0, 17 + cut * 9, 60}, -cut * 3, 4 + cut);
                        }
                        same(font, texts[k], inks[i], (struct du_rect){0, 0, W, H}, W - 30, H - 6);
                    }
                }
    }
    unsigned long hits, misses, resets;
    du_glyph_cache_stats(&hits, &misses, &resets);
    printf("PASS glyph cache: %lu drawings byte-identical to the per-pixel path (smoothed and unsmoothed, %d faces; hits %lu, built %lu, emptied %lu)\n",
           compared - differing, DESK_FONTS, hits, misses, resets);
    assert(!differing && misses > 0 && hits > misses);

    /* A Files Details page: 40 rows of name, size, type and date over the window colour, selection on two rows. */
    desk_theme = desk_theme_at(0);
    static uint32_t page[760 * 520];
    struct du_canvas c = {page, 760, 520, {0, 0, 760, 520}};
    double ms[2];
    for (int enabled = 0; enabled < 2; enabled++) {
        du_glyph_cache_enabled = enabled;
        double t0 = now_ms();
        for (int rep = 0; rep < 60; rep++) {
            for (int i = 0; i < 760 * 520; i++) page[i] = 0xffffffu;
            for (int r = 0; r < 40; r++) {
                char name[32], size[16]; snprintf(name, sizeof(name), "MSVCRT%02d.DLL", r); snprintf(size, sizeof(size), "%d KB", 17 * r + 3);
                uint32_t ink = r == 5 || r == 6 ? 0xffffffu : 0x111111u;
                if (ink == 0xffffffu) for (int y = 0; y < 18; y++) for (int x = 0; x < 740; x++) page[(40 + r * 18 + y) % 520 * 760 + x] = 0x31639cu;
                du_text(&c, 24, (40 + r * 18) % 500, name, ink); du_text(&c, 260, (40 + r * 18) % 500, size, ink);
                du_text(&c, 340, (40 + r * 18) % 500, "Application Extension", ink); du_text(&c, 520, (40 + r * 18) % 500, "11/20/2026 3:57 AM", ink);
            }
        }
        ms[enabled] = (now_ms() - t0) / 60;
    }
    du_glyph_cache_enabled = 1;
    printf("TIMING glyph cache: Details page text (160 strings) host %.3f ms per-pixel, %.3f ms cached (%.2fx)\n", ms[0], ms[1], ms[0] / ms[1]);
    return 0;
}
