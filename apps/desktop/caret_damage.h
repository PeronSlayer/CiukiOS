/* fx-areafix1: is a client's damage a caret blink?
 *
 * Windows 98 blinks a text caret by inverting it on a timer owned by the
 * system (SetCaretBlinkTime; the default blink time is 530 ms), not by
 * repainting the window: an idle text editor is idle. CiukiOS programs blink
 * their caret themselves (libdeskui widgets.c du_caret_step, the same 530 ms;
 * Win32 programs through USER32's caret timer), so each blink reaches the
 * desktop as a small DAMAGE of the same rectangle. The area self-test's
 * settle detector ("drew nothing for 700 ms") must not take that for a
 * program still loading, but must still see any other repaint.
 *
 * A damage is a caret blink when it is small (at most DESK_CARET_MAX_W x
 * DESK_CARET_MAX_H surface pixels: a 1-2 px bar or a terminal's cell-wide
 * underline, also at large font scales) and repeats the client's previous
 * small damage exactly, at least DESK_CARET_MIN_NS later (a blink toggles at
 * the blink time; anything faster, a spinner or a progress animation, is a
 * repaint). The first toggle at a new position (typing, moving the caret)
 * is a repaint. Larger damage never resets the tracker: a caret keeps
 * blinking while the program also repaints elsewhere.
 * References: Microsoft, "SetCaretBlinkTime" and "GetCaretBlinkTime"
 * (https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcaretblinktime),
 * "About Carets" (https://learn.microsoft.com/en-us/windows/win32/menurc/about-carets).
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DESK_CARET_DAMAGE_H
#define CIUKI_DESK_CARET_DAMAGE_H
#include <stdint.h>
#define DESK_CARET_MAX_W 32
#define DESK_CARET_MAX_H 64
#define DESK_CARET_MIN_NS 200000000ull
struct desk_caret_track { int32_t x, y, w, h; uint64_t ns; };
static inline int desk_caret_damage(struct desk_caret_track *t, int32_t x, int32_t y, int32_t w, int32_t h, uint64_t now)
{
    if (w <= 0 || h <= 0 || w > DESK_CARET_MAX_W || h > DESK_CARET_MAX_H) return 0;
    int blink = t->w && t->x == x && t->y == y && t->w == w && t->h == h && now >= t->ns && now - t->ns >= DESK_CARET_MIN_NS;
    t->x = x; t->y = y; t->w = w; t->h = h; t->ns = now;
    return blink;
}
#endif
