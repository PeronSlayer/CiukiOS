/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: see tabs.h. */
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
