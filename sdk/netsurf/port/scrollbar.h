/* SPDX-License-Identifier: MIT
 * nsband round 2: NetSurf's framebuffer scroll bars (fbtk/scroll.c, patch 0050) in the CiukiOS toolkit's
 * look. Everything here is libdeskui's own scroll bar (du_sb_draw, du_sb_part, du_sb_apply, du_sb_grab,
 * du_sb_drag, docs/design/ciukios-design-language.md: 16 px, theme colours); only the arguments are fbtk's
 * (minimum, maximum, thumb = the visible size, position). A bar is `w` x `h` pixels, vertical or not. */
#ifndef CIUKI_NETSURF_SCROLLBAR_H
#define CIUKI_NETSURF_SCROLLBAR_H
#include <stdint.h>

struct ciuki_scrollbar { int w, h, vertical, min, max, thumb, position; };

/** Paint the bar with its top-left corner at (x, y) of a canvas of \a stride_px x \a height pixels;
 *  \a pressed is the part held (1 arrow up/left, 2 page up/left, 3 thumb, 4 page down/right, 5 arrow). */
void ciuki_scrollbar_draw(uint32_t *pixels, int stride_px, int height, int x, int y,
		const struct ciuki_scrollbar *bar, int pressed);
/** The part (as above, 0 none) at (px, py) relative to the bar. */
int ciuki_scrollbar_part(const struct ciuki_scrollbar *bar, int px, int py);
/** The position after pressing \a part: the arrows move by \a line, the pages as the toolkit's. */
int ciuki_scrollbar_step(const struct ciuki_scrollbar *bar, int part, int line);
/** Where the thumb was grabbed (pass to ciuki_scrollbar_drag) and the position for the pointer at (px, py). */
int ciuki_scrollbar_grab(const struct ciuki_scrollbar *bar, int px, int py);
int ciuki_scrollbar_drag(const struct ciuki_scrollbar *bar, int px, int py, int grab);
#endif
