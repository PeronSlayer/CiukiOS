/* fx-resize: CiukPaint (apps/paint) at its minimum (360x384, main.c du_window_open_resizable), default (640x480,
 * acc_window_size on a 1024x768 desktop) and maximised sizes, with a 400x300 landscape picture open at 100%; then
 * zoomed to 400% (both scroll bars). SPDX-License-Identifier: MIT */
#include "paint.h"
#include "resize_audit.h"
#include <assert.h>

static void picture(const char *path)
{
    struct paint_image im = { 400, 300, calloc(400 * 300, 4) }; assert(im.pixels);
    for (int y = 0; y < 300; y++)
        for (int x = 0; x < 400; x++) {
            uint32_t c = y < 200 ? (uint32_t)((90 + y / 4) << 16 | (150 + y / 4) << 8 | 235) : 0x3c9a3cu;   /* sky, meadow */
            int sx = x - 320, sy = y - 60, dx = x - 140, dy = y - 215;
            if (sx * sx + sy * sy < 900) c = 0xffd800u;                                                 /* sun */
            if (dx * dx / 4 + dy * dy < 900) c = 0xc08040u;                                             /* Ciuki's body */
            if ((x - 200) * (x - 200) + (y - 190) * (y - 190) < 500) c = 0xa06030u;                     /* head */
            if (y > 160 && y < 200 && (x / 30) % 3 == 0 && x < 90) c = 0x6a4a2au;                       /* fence */
            im.pixels[y * 400 + x] = c;
        }
    assert(!paint_write_image(path, PAINT_BMP24, &im));
    free(im.pixels);
}

int main(int argc, char **argv)
{
    static struct du_ui ui;
    char path[1024]; const char *tmp = getenv("TMPDIR");
    snprintf(path, sizeof(path), "%s/Ciuki in the meadow.bmp", tmp ? tmp : ".");
    picture(path);
    int failures = 0;
    static const char *names[] = { "paint-picture", "paint-zoom400" };
    for (int view = 0; view < 2; view++) {
        uint32_t *pixels = calloc(PAINT_W * PAINT_H, 4); assert(pixels);
        du_init(&ui, pixels, PAINT_W, PAINT_H);
        assert(!paint_attach(&ui));
        assert(!paint_open(path));
        if (view == 1) paint_command(M_Z4);
        du_render(&ui);
        struct ra_case c = { .name = names[view], .default_w = PAINT_W, .default_h = PAINT_H, .min_w = 360, .min_h = 384,
                             .folder = argc > 1 ? argv[1] : NULL };
        failures += ra_run(&c, &ui, &pixels);
        paint_detach();
        du_release(&ui);
        free(pixels);
    }
    remove(path);
    return failures ? 1 : 0;
}
