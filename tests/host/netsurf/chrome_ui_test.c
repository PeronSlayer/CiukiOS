/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: the tab list, the address suggestions, the smooth-scroll
 * easing and the browser window's controls rendered with the toolkit.
 *
 *   chrome_ui_test unit
 *   chrome_ui_test frame <width> <height> <out.xrgb> <scenario>
 *
 * Scenarios: single (one tab, no suggestions), tabs (four tabs, the second
 * active), suggest (three tabs and an open suggestion list). The language
 * comes from the environment (LC_MESSAGES, CIUKI_LOCALE_DIR). */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "apps/libdeskui/deskui.h"
#include "sdk/netsurf/port/chrome_ui.h"
#include "sdk/netsurf/port/smooth.h"
#include "sdk/netsurf/port/l10n.h"

static void unit_tabs(void)
{
	struct ciuki_tabs t;
	char label[64];
	int y = 120;

	ciuki_tabs_init(&t, NULL);
	assert(t.count == 1 && t.active == 0 && !t.tab[0].url[0]);
	ciuki_tab_label(&t.tab[0], "New tab", label, sizeof(label));
	assert(!strcmp(label, "New tab"));

	ciuki_tabs_update(&t, 0, "https://www.example.org/a/b?c", NULL, &y);
	ciuki_tab_label(&t.tab[0], "New tab", label, sizeof(label));
	assert(!strcmp(label, "www.example.org"));	/* the host when there is no title */
	ciuki_tabs_update(&t, 0, NULL, "Example", NULL);
	assert(t.tab[0].scroll_y == 120 && !strcmp(t.tab[0].url, "https://www.example.org/a/b?c"));
	ciuki_tab_label(&t.tab[0], "New tab", label, sizeof(label));
	assert(!strcmp(label, "Example"));

	/* a new tab opens after the active one and becomes active */
	assert(ciuki_tabs_open(&t, "http://b.test/") == 1 && t.active == 1);
	assert(ciuki_tabs_open(&t, "http://c.test/") == 2 && t.active == 2);
	ciuki_tabs_select(&t, 0);
	assert(ciuki_tabs_open(&t, "http://d.test/") == 1 && t.active == 1 && t.count == 4);
	assert(!strcmp(t.tab[2].url, "http://b.test/") && !strcmp(t.tab[3].url, "http://c.test/"));

	/* next/previous wrap */
	assert(ciuki_tabs_next(&t) == 2 && ciuki_tabs_next(&t) == 3 && ciuki_tabs_next(&t) == 0);
	assert(ciuki_tabs_previous(&t) == 3 && ciuki_tabs_previous(&t) == 2);
	ciuki_tabs_select(&t, 99);			/* out of range: ignored */
	assert(t.active == 2);

	/* closing the active tab activates the one to its right, else its left */
	assert(ciuki_tabs_close(&t, 2) == 2 && t.count == 3 && !strcmp(t.tab[2].url, "http://c.test/"));
	assert(ciuki_tabs_close(&t, 2) == 1 && t.count == 2 && t.active == 1);
	/* closing a tab left of the active one keeps the same tab active */
	ciuki_tabs_select(&t, 1);
	assert(ciuki_tabs_close(&t, 0) == 0 && t.count == 1 && !strcmp(t.tab[0].url, "http://d.test/"));
	/* the last tab is not removed, it becomes blank */
	assert(ciuki_tabs_close(&t, 0) == 0 && t.count == 1 && !t.tab[0].url[0] && !t.tab[0].title[0]);

	/* the table is bounded */
	for (unsigned i = 1; i < CIUKI_TABS_MAX; i++)
		assert(ciuki_tabs_open(&t, "http://x.test/") >= 0);
	assert(t.count == CIUKI_TABS_MAX && ciuki_tabs_open(&t, "http://y.test/") == -1);

	/* a title cut to fit ends on a character boundary */
	struct ciuki_tab u8 = { .title = "caf\xc3\xa9 \xc3\xa9\xc3\xa9\xc3\xa9" };
	for (size_t n = 1; n < 12; n++) {
		char out[16];
		ciuki_tab_label(&u8, "x", out, n);
		for (const unsigned char *p = (const unsigned char *) out; *p; p++)
			if ((*p & 0xc0) == 0x80)
				assert(p > (const unsigned char *) out && (p[-1] & 0x80));	/* continuation follows a lead */
		size_t len = strlen(out);
		assert(len < n);
		if (len && (unsigned char) out[len - 1] >= 0xc0)
			assert(0);			/* never ends on a lead byte */
	}
	struct ciuki_tab oversize = { 0 };
	memset(oversize.url, 'a', sizeof(oversize.url) - 1);
	ciuki_tab_label(&oversize, "x", label, sizeof(label));
	assert(strlen(label) < sizeof(label));
}

static struct ciuki_suggest_entry entry(const char *url, const char *title, unsigned visits, uint64_t last, int bookmark)
{
	struct ciuki_suggest_entry e = { .visits = visits, .last_visit = last, .bookmark = bookmark };
	snprintf(e.url, sizeof(e.url), "%s", url);
	snprintf(e.title, sizeof(e.title), "%s", title);
	return e;
}

static void unit_suggest(void)
{
	struct ciuki_suggest_entry e[] = {
		entry("https://en.wikipedia.org/wiki/Dog", "Dog - Wikipedia", 3, 100, 0),
		entry("https://www.example.org/", "Example Domain", 1, 50, 0),
		entry("https://example.net/docs/dog-care", "Dog care guide", 9, 300, 0),
		entry("https://ciuki.example/", "Ciuki the dog", 1, 10, 1),
		entry("https://www.rust-lang.org/", "Rust", 2, 200, 0),
	};
	struct ciuki_suggestion out[CIUKI_SUGGEST_MAX];
	char label[512];

	assert(ciuki_suggest(e, 5, "", out, 8) == 0);
	assert(ciuki_suggest(e, 5, "zzz", out, 8) == 0);
	/* the address start after "www." ranks first, case-folded */
	unsigned n = ciuki_suggest(e, 5, "EXAMPLE", out, 8);
	assert(n == 3);
	assert(out[0].bookmark == 0);
	assert(!strcmp(out[0].url, "https://www.example.org/") || !strcmp(out[0].url, "https://example.net/docs/dog-care"));
	/* every word typed must match */
	n = ciuki_suggest(e, 5, "dog care", out, 8);
	assert(n == 1 && !strcmp(out[0].url, "https://example.net/docs/dog-care"));
	/* bookmarks before visited pages for the same kind of match */
	n = ciuki_suggest(e, 5, "dog", out, 8);
	assert(n == 3);
	/* the position of the match first (address word start, then title word start), the bookmark
	 * after it, then visits: Dog care (9 visits) before Wikipedia (3), the bookmark's title match last */
	assert(!strcmp(out[0].url, "https://example.net/docs/dog-care"));
	assert(!strcmp(out[1].url, "https://en.wikipedia.org/wiki/Dog"));
	assert(!strcmp(out[2].url, "https://ciuki.example/") && out[2].bookmark);
	/* at the same position a bookmark ranks before a visited page, whatever the visits */
	struct ciuki_suggest_entry pair[2] = { entry("https://a.test/dog", "", 40, 9, 0), entry("https://b.test/dog", "", 1, 1, 1) };
	assert(ciuki_suggest(pair, 2, "dog", out, 8) == 2 && out[0].bookmark);
	/* the same address is listed once, the bookmark wins */
	struct ciuki_suggest_entry twin[2] = { entry("https://a.test/", "A", 5, 9, 0), entry("https://a.test/", "A", 1, 1, 1) };
	assert(ciuki_suggest(twin, 2, "a.test", out, 8) == 1 && out[0].bookmark);
	/* max is honoured and bounded by CIUKI_SUGGEST_MAX */
	assert(ciuki_suggest(e, 5, "e", out, 2) == 2);
	struct ciuki_suggest_entry many[20];
	for (int i = 0; i < 20; i++) {
		char url[64];
		snprintf(url, sizeof(url), "https://site.test/p%d", i);
		many[i] = entry(url, "Page", (unsigned) i, (uint64_t) i, 0);
	}
	assert(ciuki_suggest(many, 20, "page", out, 100) == CIUKI_SUGGEST_MAX);
	/* labels: title and address, or the address alone */
	ciuki_suggestion_label(&out[0], label, sizeof(label));
	assert(label[0]);
	struct ciuki_suggestion bare = { .url = "http://bare.test/" };
	ciuki_suggestion_label(&bare, label, sizeof(label));
	assert(!strcmp(label, "http://bare.test/"));
	char tiny[8];
	ciuki_suggestion_label(&bare, tiny, sizeof(tiny));
	assert(strlen(tiny) < sizeof(tiny));
}

static void unit_smooth(void)
{
	/* 3/8 of the rest, at least a pixel, never past the target, both ways */
	for (int rest = -5000; rest <= 5000; rest++) {
		int left = rest, frames = 0;
		while (left) {
			int step = ciuki_smooth_step(left);
			assert(step != 0);
			assert((left > 0 && step > 0 && step <= left) || (left < 0 && step < 0 && step >= left));
			left -= step;
			frames++;
			assert(frames < 64);
		}
	}
	assert(ciuki_smooth_step(0) == 0 && ciuki_smooth_step(1) == 1 && ciuki_smooth_step(-1) == -1);
	assert(ciuki_smooth_step(8) == 3 && ciuki_smooth_step(-8) == -3);
	/* a 1000 px scroll ends in about 2.5 ln(n) + 2 = 19 frames: well under 0.4 s */
	int left = 1000, frames = 0;
	while (left) {
		left -= ciuki_smooth_step(left);
		frames++;
	}
	assert(frames <= 20 && frames * CIUKI_SMOOTH_FRAME_MS < 400);
}

static uint32_t *pixels;
static struct du_ui *ui;
static void ignore(struct du_ui *u, const struct du_event *e, void *arg) { (void) u; (void) e; (void) arg; }

static void unit_chrome(void)
{
	enum { W = 800, H = 600 };
	pixels = calloc((size_t) W * H + 1, 4);
	ui = calloc(1, sizeof(*ui));
	assert(pixels && ui);
	du_init(ui, pixels, W, H);
	ui->event = ignore;
	ciuki_chrome_ui_build(ui);
	ciuki_chrome_ui_layout(ui, W, H, 1, 0);
	assert(du_get(ui, TABS) && !du_get(ui, TABS)->hidden);
	assert(du_get(ui, BACK)->box.y == CIUKI_CHROME_TABS_H + 4);
	assert(du_get(ui, URL)->box.x + du_get(ui, URL)->box.w == W - 6);
	assert(du_get(ui, STATUS)->box.w == W && du_get(ui, POPUP_ALLOW)->hidden);
	ciuki_chrome_ui_layout(ui, W, H, 0, 1);
	assert(du_get(ui, TABS)->hidden && du_get(ui, BACK)->box.y == 4);
	assert(!du_get(ui, POPUP_ALLOW)->hidden && du_get(ui, STATUS)->box.w == W - 144);
	assert(CIUKI_CHROME_TOP(0) == CIUKI_CHROME_TOOLBAR_H && CIUKI_CHROME_TOP(1) == CIUKI_CHROME_TOOLBAR_H + CIUKI_CHROME_TABS_H);

	struct ciuki_suggestion s[2] = { { .url = "http://a.test/", .title = "A" }, { .url = "http://b.test/" } };
	ciuki_chrome_ui_set_suggestions(ui, s, 2);
	assert(!strcmp(ciuki_chrome_ui_suggestion_url(0), "http://a.test/"));
	assert(!strcmp(ciuki_chrome_ui_suggestion_url(1), "http://b.test/"));
	assert(!strcmp(ciuki_chrome_ui_suggestion_url(CIUKI_SUGGEST_MAX), ""));
	ciuki_chrome_ui_set_suggestions(ui, s, 0);
}

static void scenario(int w, int h, const char *name, const char *path)
{
	struct ciuki_tabs t;
	struct ciuki_suggestion s[4];
	unsigned count = 0;

	pixels = calloc((size_t) w * h + 1, 4);
	ui = calloc(1, sizeof(*ui));
	assert(pixels && ui);
	pixels[(size_t) w * h] = 0x5a5a5a5au;
	du_init(ui, pixels, w, h);
	ui->event = ignore;
	ui->focused_window = 1;
	ciuki_chrome_ui_build(ui);
	ciuki_tabs_init(&t, "https://www.example.org/");
	ciuki_tabs_update(&t, 0, NULL, "Example Domain", NULL);
	if (strcmp(name, "single")) {
		ciuki_tabs_open(&t, "https://en.wikipedia.org/wiki/Dog");
		ciuki_tabs_update(&t, 1, NULL, "Dog - Wikipedia", NULL);
		ciuki_tabs_open(&t, NULL);
		ciuki_tabs_open(&t, "https://ciuki.example/a/very/long/address/that/has/no/title/at/all");
		ciuki_tabs_select(&t, 1);
	}
	if (!strcmp(name, "suggest")) {
		ciuki_tabs_close(&t, 3);
		ciuki_tabs_select(&t, 1);
	}
	ciuki_chrome_ui_layout(ui, w, h, 1, !strcmp(name, "tabs"));
	ciuki_chrome_ui_set_tabs(ui, &t);
	snprintf(du_get(ui, URL)->text, sizeof(du_get(ui, URL)->text), "%s", !strcmp(name, "suggest") ? "dog" : t.tab[t.active].url);
	du_get(ui, URL)->cursor = (int) strlen(du_get(ui, URL)->text);
	if (!strcmp(name, "suggest")) {
		count = 3;
		snprintf(s[0].url, sizeof(s[0].url), "https://en.wikipedia.org/wiki/Dog");
		snprintf(s[0].title, sizeof(s[0].title), "Dog - Wikipedia");
		snprintf(s[1].url, sizeof(s[1].url), "https://ciuki.example/");
		snprintf(s[1].title, sizeof(s[1].title), "Ciuki the dog");
		s[1].bookmark = 1;
		snprintf(s[2].url, sizeof(s[2].url), "https://example.net/docs/dog-care");
		s[2].title[0] = 0;
		ciuki_chrome_ui_set_suggestions(ui, s, count);
	}
	du_render(ui);
	assert(pixels[(size_t) w * h] == 0x5a5a5a5au);
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(pixels, 4, (size_t) w * h, f) == (size_t) w * h);
	fclose(f);
}

int main(int argc, char **argv)
{
	if (argc >= 2 && !strcmp(argv[1], "unit")) {
		unit_tabs();
		unit_suggest();
		unit_smooth();
		unit_chrome();
		puts("chrome_ui unit ok");
		return 0;
	}
	if (argc == 6 && !strcmp(argv[1], "frame")) {
		scenario(atoi(argv[2]), atoi(argv[3]), argv[5], argv[4]);
		printf("chrome_ui frame ok %s\n", argv[5]);
		return 0;
	}
	fprintf(stderr, "usage\n");
	return 2;
}
