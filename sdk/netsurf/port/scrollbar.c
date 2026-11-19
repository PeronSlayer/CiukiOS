/* SPDX-License-Identifier: MIT
 * nsband round 2: see scrollbar.h. */
#include "scrollbar.h"
#include "apps/libdeskui/deskui.h"
#include "apps/libdeskui/internal.h"

static struct du_sb geometry(const struct ciuki_scrollbar *b, int x, int y)
{
	int total = b->max - b->min, page = b->thumb, value = b->position - b->min;
	return (struct du_sb){ { x, y, b->w, b->h }, b->vertical, value, total, page };
}

void ciuki_scrollbar_draw(uint32_t *pixels, int stride_px, int height, int x, int y,
		const struct ciuki_scrollbar *bar, int pressed)
{
	struct du_canvas c = { pixels, stride_px, height, { 0, 0, stride_px, height } };
	struct du_sb s = geometry(bar, x, y);
	c.clip = du_intersection(c.clip, s.box);
	du_sb_draw(&c, &s, pressed);
}

int ciuki_scrollbar_part(const struct ciuki_scrollbar *bar, int px, int py)
{
	struct du_sb s = geometry(bar, 0, 0);
	return du_sb_part(&s, px, py);
}

int ciuki_scrollbar_step(const struct ciuki_scrollbar *bar, int part, int line)
{
	struct du_sb s = geometry(bar, 0, 0);
	int v;
	if (part == 1 || part == 5)
		v = du_sb_clamp(s.value + (part == 1 ? -line : line), s.total, s.page);
	else
		v = du_sb_apply(&s, part);
	return bar->min + v;
}

int ciuki_scrollbar_grab(const struct ciuki_scrollbar *bar, int px, int py)
{
	struct du_sb s = geometry(bar, 0, 0);
	return du_sb_grab(&s, px, py);
}

int ciuki_scrollbar_drag(const struct ciuki_scrollbar *bar, int px, int py, int grab)
{
	struct du_sb s = geometry(bar, 0, 0);
	return bar->min + du_sb_drag(&s, px, py, grab);
}
