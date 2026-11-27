/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: see tabs.h. */
#include <stdint.h>
#include <string.h>
#include "tabs.h"

static void copy(char *dst, size_t n, const char *src)
{
	size_t len = src ? strlen(src) : 0;
	if (len >= n) {
		len = n - 1;
		/* never cut a UTF-8 sequence */
		while (len > 0 && ((unsigned char) src[len] & 0xc0) == 0x80)
			len--;
	}
	if (len)
		memcpy(dst, src, len);
	dst[len] = 0;
}

void ciuki_tabs_init(struct ciuki_tabs *t, const char *url)
{
	memset(t, 0, sizeof(*t));
	t->count = 1;
	copy(t->tab[0].url, sizeof(t->tab[0].url), url);
}

int ciuki_tabs_open(struct ciuki_tabs *t, const char *url)
{
	unsigned at;
	if (t->count >= CIUKI_TABS_MAX)
		return -1;
	at = t->active + 1;
	memmove(&t->tab[at + 1], &t->tab[at], (t->count - at) * sizeof(t->tab[0]));
	memset(&t->tab[at], 0, sizeof(t->tab[at]));
	copy(t->tab[at].url, sizeof(t->tab[at].url), url);
	t->count++;
	t->active = at;
	return (int) at;
}

unsigned ciuki_tabs_close(struct ciuki_tabs *t, unsigned i)
{
	if (i >= t->count)
		return t->active;
	if (t->count == 1) {
		memset(&t->tab[0], 0, sizeof(t->tab[0]));
		t->active = 0;
		return 0;
	}
	memmove(&t->tab[i], &t->tab[i + 1], (t->count - i - 1) * sizeof(t->tab[0]));
	memset(&t->tab[t->count - 1], 0, sizeof(t->tab[0]));
	t->count--;
	if (i < t->active)
		t->active--;
	else if (i == t->active && t->active >= t->count)
		t->active = t->count - 1;
	return t->active;
}

void ciuki_tabs_select(struct ciuki_tabs *t, unsigned i)
{
	if (i < t->count)
		t->active = i;
}

unsigned ciuki_tabs_next(struct ciuki_tabs *t)
{
	t->active = (t->active + 1) % t->count;
	return t->active;
}

unsigned ciuki_tabs_previous(struct ciuki_tabs *t)
{
	t->active = (t->active + t->count - 1) % t->count;
	return t->active;
}

void ciuki_tabs_update(struct ciuki_tabs *t, unsigned i, const char *url,
		const char *title, const int *scroll_y)
{
	if (i >= t->count)
		return;
	if (url)
		copy(t->tab[i].url, sizeof(t->tab[i].url), url);
	if (title)
		copy(t->tab[i].title, sizeof(t->tab[i].title), title);
	if (scroll_y)
		t->tab[i].scroll_y = *scroll_y < 0 ? 0 : *scroll_y;
}

void ciuki_tab_label(const struct ciuki_tab *tab, const char *blank,
		char *out, size_t n)
{
	const char *s = tab->title;
	char host[CIUKI_TAB_TITLE];
	if (!n)
		return;
	if (!s[0] && tab->url[0]) {
		/* the host of scheme://host/... */
		const char *p = strstr(tab->url, "://");
		size_t len;
		p = p ? p + 3 : tab->url;
		len = strcspn(p, "/?#");
		if (len >= sizeof(host))
			len = sizeof(host) - 1;
		memcpy(host, p, len);
		host[len] = 0;
		s = host[0] ? host : tab->url;
	}
	if (!s[0])
		s = blank;
	copy(out, n, s);
}

size_t ciuki_tab_bytes(size_t html_source, size_t other_source, uint64_t image_pixels)
{
	uint64_t total = (uint64_t) html_source * 8u + (uint64_t) other_source * 2u;

	if (image_pixels > (UINT64_MAX - total) / 4u)
		return SIZE_MAX;
	total += image_pixels * 4u;
	return total > SIZE_MAX ? SIZE_MAX : (size_t) total;
}

size_t ciuki_tab_budget(size_t free_bytes, size_t held)
{
	size_t all = free_bytes > SIZE_MAX - held ? SIZE_MAX : free_bytes + held;
	size_t each = all / CIUKI_TABS_MAX;

	return each < CIUKI_TAB_BUDGET_MIN ? CIUKI_TAB_BUDGET_MIN :
		each > CIUKI_TAB_BUDGET_MAX ? CIUKI_TAB_BUDGET_MAX : each;
}

int ciuki_tabs_pick_unload(const struct ciuki_tabs *t, size_t free_bytes, size_t budget)
{
	int over = -1, oldest = -1;

	for (unsigned i = 0; i < t->count; i++) {
		const struct ciuki_tab *tab = &t->tab[i];

		if (i == t->active || tab->unloaded || tab->loading || !tab->handle || !tab->url[0])
			continue;
		if (tab->bytes > budget && (over < 0 || tab->bytes > t->tab[over].bytes))
			over = (int) i;
		if (oldest < 0 || tab->shown_at < t->tab[oldest].shown_at)
			oldest = (int) i;
	}
	if (over >= 0)
		return over;
	return free_bytes < CIUKI_TAB_LOW_FREE ? oldest : -1;
}

void ciuki_tabs_unloaded(struct ciuki_tabs *t, unsigned i)
{
	if (i >= t->count)
		return;
	t->tab[i].handle = NULL;
	t->tab[i].unloaded = 1;
	t->tab[i].loading = 0;
	t->tab[i].bytes = 0;
}

void ciuki_tab_icon_clear(struct ciuki_tab *t)
{
	t->has_icon = 0;
	memset(t->icon, 0, sizeof(t->icon));
}

int ciuki_tab_icon_set(struct ciuki_tab *t, const uint8_t *rgba, int w, int h, size_t stride, int opaque)
{
	ciuki_tab_icon_clear(t);
	if (!rgba || w <= 0 || h <= 0 || w > 1024 || h > 1024 || stride < (size_t) w * 4)
		return -1;
	for (int dy = 0; dy < CIUKI_TAB_ICON; dy++) {
		int y0 = dy * h / CIUKI_TAB_ICON, y1 = ((dy + 1) * h + CIUKI_TAB_ICON - 1) / CIUKI_TAB_ICON;
		if (y1 <= y0)
			y1 = y0 + 1;
		if (y1 > h)
			y1 = h;
		for (int dx = 0; dx < CIUKI_TAB_ICON; dx++) {
			int x0 = dx * w / CIUKI_TAB_ICON, x1 = ((dx + 1) * w + CIUKI_TAB_ICON - 1) / CIUKI_TAB_ICON;
			uint64_t alpha = 0, red = 0, green = 0, blue = 0, count;
			if (x1 <= x0)
				x1 = x0 + 1;
			if (x1 > w)
				x1 = w;
			count = (uint64_t) (x1 - x0) * (uint64_t) (y1 - y0);
			for (int y = y0; y < y1; y++)
				for (int x = x0; x < x1; x++) {
					const uint8_t *p = rgba + (size_t) y * stride + (size_t) x * 4;
					unsigned a = opaque ? 255u : p[3];
					alpha += a;
					red += (uint64_t) p[0] * a;
					green += (uint64_t) p[1] * a;
					blue += (uint64_t) p[2] * a;
				}
			if (alpha)
				t->icon[dy * CIUKI_TAB_ICON + dx] = (uint32_t) ((alpha + count / 2) / count) << 24 | (uint32_t) ((red + alpha / 2) / alpha) << 16 |
					(uint32_t) ((green + alpha / 2) / alpha) << 8 | (uint32_t) ((blue + alpha / 2) / alpha);
		}
	}
	t->has_icon = 1;
	return 0;
}
