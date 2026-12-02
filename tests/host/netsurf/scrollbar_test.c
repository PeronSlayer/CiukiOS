/* SPDX-License-Identifier: MIT
 * nsband round 2: the page scroll bars of the browser window (ciuki/scrollbar.c, used by fbtk/scroll.c, patch 0050) are
 * the toolkit's scroll bar. Real frames at the default 800x700 window and at 640x480, in every theme: the pixels
 * equal libdeskui's du_sb_draw of the same bar (arrows, track, thumb, pressed parts), the thumb is proportional, the
 * track pages, the arrows move by a line and the thumb drags. */
#include "../desktop/present_stub.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "apps/libdeskui/deskui.h"
#include "apps/libdeskui/internal.h"
#include "apps/desktop/theme.h"
#include "sdk/netsurf/port/scrollbar.h"

#define BAR 16
static uint32_t *frame_a, *frame_b;

static int differs(const uint32_t *a, const uint32_t *b, int n)
{ int d = 0; for (int i = 0; i < n; i++) d += a[i] != b[i]; return d; }

static void compare(int win_w, int win_h, int vertical, int min, int max, int thumb, int position, int pressed)
{
	/* the bar's place in the window: below the 58 px chrome, above the 22 px status; the other bar 16 px away */
	int x = vertical ? win_w - BAR : 0, y = vertical ? 58 : win_h - 22 - BAR;
	struct ciuki_scrollbar bar = { vertical ? BAR : win_w - BAR, vertical ? win_h - 58 - 22 - BAR : BAR, vertical, min, max, thumb, position };
	size_t n = (size_t) win_w * win_h;
	struct du_canvas cb = { frame_b, win_w, win_h, { 0, 0, win_w, win_h } };
	struct du_sb s = { { x, y, bar.w, bar.h }, vertical, position - min, max - min, thumb };

	for (size_t i = 0; i < n; i++) frame_a[i] = frame_b[i] = 0xff123456;
	ciuki_scrollbar_draw(frame_a, win_w, win_h, x, y, &bar, pressed);
	du_sb_draw(&cb, &s, pressed);
	assert(!differs(frame_a, frame_b, (int) n));
	/* nothing outside the bar */
	for (int yy = 0; yy < win_h; yy++)
		for (int xx = 0; xx < win_w; xx++)
			if (xx < x || xx >= x + bar.w || yy < y || yy >= y + bar.h)
				assert(frame_a[(size_t) yy * win_w + xx] == 0xff123456);
	/* and the bar is painted, not left as the fill */
	int painted = 0;
	for (int yy = y; yy < y + bar.h; yy++)
		for (int xx = x; xx < x + bar.w; xx++)
			painted += frame_a[(size_t) yy * win_w + xx] != 0xff123456;
	assert(painted >= bar.w * bar.h - 16);	/* rounded Platinum arrow corners keep the surface behind */
}

static void behaviour(int h)
{
	struct ciuki_scrollbar v = { BAR, h, 1, 0, 3000, h - 40, 600 };
	int thumb_part = 0, p;

	assert(ciuki_scrollbar_part(&v, 4, 4) == 1 && ciuki_scrollbar_part(&v, 4, h - 4) == 5);
	/* proportional thumb: the track is h - 32, the thumb (h - 40) / 3000 of it, at least the toolkit's 8 px */
	for (int y = BAR; y < h - BAR; y++)
		if (ciuki_scrollbar_part(&v, 4, y) == 3) thumb_part++;
	int expect = (int) ((int64_t) (h - 2 * BAR) * (h - 40) / 3000);
	assert(thumb_part == (expect < 8 ? 8 : expect));
	/* the arrows move by the line given, the pages by the toolkit's page step; always inside the range */
	assert(ciuki_scrollbar_step(&v, 1, 100) == 500 && ciuki_scrollbar_step(&v, 5, 100) == 700);
	v.position = 0; assert(ciuki_scrollbar_step(&v, 1, 100) == 0 && ciuki_scrollbar_step(&v, 2, 100) == 0);
	assert(ciuki_scrollbar_step(&v, 4, 100) == (h - 40) - 1);
	v.position = 3000 - (h - 40); assert(ciuki_scrollbar_step(&v, 5, 100) == v.position);
	/* a track click is above or below the thumb */
	v.position = 600;
	p = ciuki_scrollbar_part(&v, 4, BAR + 1); assert(p == 2);
	p = ciuki_scrollbar_part(&v, 4, h - BAR - 1); assert(p == 4);
	/* drag the thumb from its middle to the far end and back */
	int mid = BAR, found = 0;
	for (int y = BAR; y < h - BAR; y++) if (ciuki_scrollbar_part(&v, 4, y) == 3) { if (!found) mid = y + thumb_part / 2; found = 1; }
	int grab = ciuki_scrollbar_grab(&v, 4, mid);
	assert(ciuki_scrollbar_drag(&v, 4, h, grab) == 3000 - (h - 40));
	assert(ciuki_scrollbar_drag(&v, 4, 0, grab) == 0);
	/* a document that fits: nothing to scroll, the toolkit shows the thumb-less disabled bar */
	struct ciuki_scrollbar flat = { BAR, h, 1, 0, h - 40, h - 40, 0 };
	assert(ciuki_scrollbar_part(&flat, 4, h / 2) == 0 && ciuki_scrollbar_step(&flat, 5, 100) == 0);
}

int main(void)
{
	static const int sizes[2][2] = { { 800, 700 }, { 640, 480 } };
	frame_a = malloc(1024 * 768 * 4); frame_b = malloc(1024 * 768 * 4);
	assert(frame_a && frame_b && desk_theme_count() >= 2);
	for (int t = 0; t < desk_theme_count(); t++) {
		assert(desk_theme_use(desk_theme_at(t)->name) == 0);
		for (int s = 0; s < 2; s++) {
			int w = sizes[s][0], h = sizes[s][1];
			for (int vertical = 0; vertical < 2; vertical++) {
				int len = vertical ? h - 58 - 22 - BAR : w - BAR;
				for (int pressed = 0; pressed <= 5; pressed++) {
					compare(w, h, vertical, 0, 4000, len, 0, pressed);		/* the whole document: disabled */
					compare(w, h, vertical, 0, 4000, len / 3, 0, pressed);		/* thumb at the start */
					compare(w, h, vertical, 0, 4000, len / 3, 1500, pressed);	/* the middle */
					compare(w, h, vertical, 0, 4000, len / 3, 4000 - len / 3, pressed);	/* the end */
					compare(w, h, vertical, 0, 90000, 20, 40000, pressed);		/* a very long page: the 8 px thumb */
				}
			}
			behaviour(h - 58 - 22 - BAR);
		}
	}
	free(frame_a); free(frame_b);
	puts("scrollbar frames ok");
	return 0;
}
