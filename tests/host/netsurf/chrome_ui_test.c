/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: the tab list, the address suggestions, the smooth-scroll
 * easing and the browser window's controls rendered with the toolkit.
 *
 *   chrome_ui_test unit
 *   chrome_ui_test frame <width> <height> <out.xrgb> <scenario>
 *
 * Scenarios: single (one tab, no suggestions), tabs (four tabs, the second
 * active), suggest (three tabs and an open suggestion list), many (eight tabs,
 * a long title, the pointer on a close box), unloaded (four tabs, two of them unloaded: dimmed titles), lib-bookmarks, lib-history,
 * lib-downloads, lib-empty (the Library panel on each page and empty), lib-move (bookmarks with a
 * row cut and a drag over a folder).
 * The language comes from the environment (LC_MESSAGES, CIUKI_LOCALE_DIR). */
#include "../desktop/present_stub.h"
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

/* fx-browser2-ui round 3: the memory of a tab and which background tab goes */
static struct ciuki_tab loaded(const char *url, size_t bytes, unsigned long shown_at)
{
	struct ciuki_tab t = { .bytes = bytes, .shown_at = shown_at, .handle = (void *) 1 };
	snprintf(t.url, sizeof(t.url), "%s", url);
	return t;
}
static void unit_tab_memory(void)
{
	/* the estimate: HTML source x8, other objects x2, images 4 bytes a pixel */
	assert(ciuki_tab_bytes(1000, 0, 0) == 8000 && ciuki_tab_bytes(0, 1000, 0) == 2000 && ciuki_tab_bytes(0, 0, 100 * 100) == 40000);
	assert(ciuki_tab_bytes(1000, 1000, 1000) == 14000);
	assert(ciuki_tab_bytes(SIZE_MAX, SIZE_MAX, UINT64_MAX / 8) == SIZE_MAX);		/* saturates, never wraps */
	/* the budget: an eighth of free + held, between 4 and 32 MiB */
	assert(ciuki_tab_budget(0, 0) == CIUKI_TAB_BUDGET_MIN);
	assert(ciuki_tab_budget(56u << 20, 0) == 7u << 20);
	assert(ciuki_tab_budget(40u << 20, 16u << 20) == 7u << 20);			/* what the tabs hold counts as capacity */
	assert(ciuki_tab_budget(1u << 30, 0) == CIUKI_TAB_BUDGET_MAX);
	assert(ciuki_tab_budget(SIZE_MAX, SIZE_MAX) == CIUKI_TAB_BUDGET_MAX);

	struct ciuki_tabs t;
	memset(&t, 0, sizeof(t));
	t.count = 5;
	t.active = 2;
	t.tab[0] = loaded("http://a.test/", 1u << 20, 5);
	t.tab[1] = loaded("http://b.test/", 9u << 20, 3);
	t.tab[2] = loaded("http://c.test/", 40u << 20, 9);			/* the tab shown is never picked, however big */
	t.tab[3] = loaded("http://d.test/", 2u << 20, 1);
	t.tab[4] = loaded("http://e.test/", 12u << 20, 4);
	size_t plenty = 100u << 20, budget = 8u << 20;
	/* over the budget: the largest background tab; nothing else while memory is plentiful */
	assert(ciuki_tabs_pick_unload(&t, plenty, budget) == 4);
	t.tab[4].bytes = 3u << 20;
	assert(ciuki_tabs_pick_unload(&t, plenty, budget) == 1);
	t.tab[1].bytes = 3u << 20;
	assert(ciuki_tabs_pick_unload(&t, plenty, budget) == -1);
	/* free memory short: the background tab shown longest ago (smallest sequence number) */
	assert(ciuki_tabs_pick_unload(&t, CIUKI_TAB_LOW_FREE - 1, budget) == 3);
	assert(ciuki_tabs_pick_unload(&t, CIUKI_TAB_LOW_FREE, budget) == -1);
	/* a tab that is loading, has no window, is unloaded already, or shows no page is not picked */
	t.tab[3].loading = 1;
	assert(ciuki_tabs_pick_unload(&t, 0, budget) == 1);		/* the oldest that can go: tab 3 is loading */
	t.tab[4].handle = NULL;
	assert(ciuki_tabs_pick_unload(&t, 0, budget) == 1);
	t.tab[1].unloaded = 1;
	assert(ciuki_tabs_pick_unload(&t, 0, budget) == 0);
	t.tab[0].url[0] = 0;
	assert(ciuki_tabs_pick_unload(&t, 0, budget) == -1);
	/* unloading drops the window, the estimate and the loading flag, keeps the rest */
	t.tab[3].loading = 0;
	t.tab[3].scroll_y = 700;
	snprintf(t.tab[3].title, sizeof(t.tab[3].title), "Dog");
	ciuki_tabs_unloaded(&t, 3);
	assert(!t.tab[3].handle && t.tab[3].unloaded && !t.tab[3].bytes && t.tab[3].scroll_y == 700 && !strcmp(t.tab[3].url, "http://d.test/") && !strcmp(t.tab[3].title, "Dog"));
	ciuki_tabs_unloaded(&t, 99);							/* out of range: ignored */
	/* the tab labels of an unloaded tab are the same */
	char label[CIUKI_TAB_TITLE];
	ciuki_tab_label(&t.tab[3], "New tab", label, sizeof(label));
	assert(!strcmp(label, "Dog"));
	/* a new tab starts clean: no id, not unloaded, no owner */
	ciuki_tabs_init(&t, NULL);
	ciuki_tabs_open(&t, "http://x.test/");
	assert(!t.tab[1].id[0] && !t.tab[1].unloaded && !t.tab[1].owner[0] && !t.tab[1].name[0] && !t.tab[1].bytes);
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
	/* fx-nsresponsive round 2: eased by time (ScrollWindowEx SW_SMOOTHSCROLL
	 * semantics). Every distance: the first frame moves at least a pixel,
	 * the offset never goes back or past the target, and it arrives
	 * CIUKI_SMOOTH_MS in, whatever the frame rate. */
	for (int distance = -5000; distance <= 5000; distance++) {
		int last = 0;
		for (unsigned t = 0; t <= CIUKI_SMOOTH_MS; t++) {
			int offset = ciuki_smooth_offset(distance, t);
			assert(distance > 0 ? offset >= last && offset <= distance :
			       distance < 0 ? offset <= last && offset >= distance : offset == 0);
			if (t == 0) assert(distance == 0 || offset != 0);
			last = offset;
		}
		assert(last == distance && ciuki_smooth_offset(distance, 60000) == distance);
	}
	/* a step at 30 frames a second is four frames (47, 80, 97, 100 %: 142, 239, 290, 300 of 300 px), so
	 * four view copies instead of the 12-16 of the 16 ms, 3/8 easing */
	assert(CIUKI_SMOOTH_FRAME_MS >= 33 && CIUKI_SMOOTH_MS <= 150);
	assert(ciuki_smooth_offset(300, 0) == 142 && ciuki_smooth_offset(300, 33) == 239 &&
	       ciuki_smooth_offset(300, 66) == 290 && ciuki_smooth_offset(300, 99) == 300);
	assert(ciuki_smooth_offset(-300, 0) == -142);
	unsigned frames = 0;
	for (unsigned t = 0; ciuki_smooth_offset(1000, t) != 1000; t += CIUKI_SMOOTH_FRAME_MS)
		frames++;
	assert(frames + 1 <= 4);
}

#define NOW 1795003200ull	/* 2026-11-18 12:00:00 UTC */

static void unit_library_more(void);
static void unit_library(void)
{
	char out[64];
	struct ciuki_library *lib = ciuki_library_new(CIUKI_LIB_BOOKMARKS, "dog");
	struct ciuki_download_log log = { 0 };

	assert(lib && lib->page == CIUKI_LIB_BOOKMARKS && !strcmp(lib->query, "dog"));
	/* only the rows that match the search text are kept: title or address, case-folded */
	assert(ciuki_library_add(lib, "https://a.test/dog", "", 0, 0, 0) == 1);
	assert(ciuki_library_add(lib, "https://b.test/", "Big DOG", 0, 0, 0) == 1);
	assert(ciuki_library_add(lib, "https://c.test/cat", "Cat", 0, 0, 0) == 0);
	assert(ciuki_library_add(lib, "", "No address", 0, 0, 0) == 0);
	assert(ciuki_library_add(lib, NULL, "No address", 0, 0, 0) == 0);
	assert(lib->count == 2 && !strcmp(lib->row[1].title, "Big DOG"));
	/* a download that did not finish has a name and no path */
	ciuki_library_reset(lib, CIUKI_LIB_DOWNLOADS, "dog");
	assert(ciuki_library_add(lib, "", "dog.zip", 5, 0, CIUKI_DL_FAILED) == 1 && ciuki_library_add(lib, "", "", 5, 0, CIUKI_DL_FAILED) == 0);
	assert(ciuki_library_add(lib, "", "cat.zip", 5, 0, CIUKI_DL_FAILED) == 0 && lib->row[0].state == CIUKI_DL_FAILED && !lib->row[0].url[0]);
	ciuki_library_reset(lib, CIUKI_LIB_BOOKMARKS, "dog");
	assert(ciuki_library_add(lib, "https://a.test/dog", "", 0, 0, 0) == 1 && ciuki_library_add(lib, "https://b.test/", "Big DOG", 0, 0, 0) == 1);
	/* the panel is bounded: the surplus is counted, never stored */
	ciuki_library_reset(lib, CIUKI_LIB_HISTORY, NULL);
	assert(lib->count == 0 && lib->page == CIUKI_LIB_HISTORY && !lib->query[0]);
	for (unsigned i = 0; i < CIUKI_LIBRARY_MAX + 5; i++) {
		char url[64];
		snprintf(url, sizeof(url), "https://site.test/%u", i);
		int r = ciuki_library_add(lib, url, "T", i, 0, 0);
		assert(r == (i < CIUKI_LIBRARY_MAX ? 1 : -1));
	}
	assert(lib->count == CIUKI_LIBRARY_MAX && lib->skipped == 5);
	/* an oversize address or title is cut on a character boundary, never overrun */
	ciuki_library_reset(lib, CIUKI_LIB_BOOKMARKS, NULL);
	char big[1200];
	memset(big, 'a', sizeof(big) - 1);
	big[sizeof(big) - 1] = 0;
	assert(ciuki_library_add(lib, big, big, 0, 0, 0) == 1);
	assert(strlen(lib->row[0].url) == CIUKI_LIBRARY_URL - 1 && strlen(lib->row[0].title) == CIUKI_LIBRARY_TITLE - 1);
	memset(big, 0, sizeof(big));
	for (int i = 0; i < 200; i++)
		strcat(big, "\xc3\xa9");
	assert(ciuki_library_add(lib, big, big, 0, 0, 0) == 1);
	assert(strlen(lib->row[1].title) % 2 == 0 && strlen(lib->row[1].url) % 2 == 0);
	free(lib);

	/* times: today, yesterday, an older day; the zone moves the day boundary */
	ciuki_library_when(NOW, 1794994200ull, 0, out, sizeof(out));
	assert(!strcmp(out, "Today 09:30"));
	ciuki_library_when(NOW, 1794958200ull, 0, out, sizeof(out));
	assert(!strcmp(out, "Yesterday 23:30"));
	ciuki_library_when(NOW, 1794958200ull, 3600, out, sizeof(out));
	assert(!strcmp(out, "Today 00:30"));
	ciuki_library_when(NOW, 1794960600ull, -8 * 3600, out, sizeof(out));
	assert(!strcmp(out, "Yesterday 16:10"));
	ciuki_library_when(NOW, 1793520000ull, 0, out, sizeof(out));
	assert(!strcmp(out, "2026-11-01"));
	ciuki_library_when(NOW, 0, 0, out, sizeof(out));
	assert(!out[0]);
	ciuki_library_when(NOW, 951782400ull, 0, out, 12);	/* 2000-02-29, in a small buffer */
	assert(!strcmp(out, "2000-02-29"));
	ciuki_library_when(NOW, 1794994200ull, 0, out, 5);
	assert(strlen(out) == 4);
	/* sizes */
	ciuki_library_size(0, out, sizeof(out)); assert(!strcmp(out, "0 B"));
	ciuki_library_size(1023, out, sizeof(out)); assert(!strcmp(out, "1023 B"));
	ciuki_library_size(1024, out, sizeof(out)); assert(!strcmp(out, "1.0 KB"));
	ciuki_library_size(1536, out, sizeof(out)); assert(!strcmp(out, "1.5 KB"));
	ciuki_library_size(1048575, out, sizeof(out)); assert(!strcmp(out, "1023.9 KB"));
	ciuki_library_size(5u * 1024 * 1024, out, sizeof(out)); assert(!strcmp(out, "5.0 MB"));
	ciuki_library_size(1ull << 30, out, sizeof(out)); assert(!strcmp(out, "1.0 GB"));
	ciuki_library_size(1ull << 50, out, sizeof(out)); assert(!strcmp(out, "1048576.0 GB"));
	/* the folder of a saved path */
	ciuki_library_folder("/Documents/a.zip", out, sizeof(out)); assert(!strcmp(out, "/Documents"));
	ciuki_library_folder("/a.zip", out, sizeof(out)); assert(!strcmp(out, "/"));
	ciuki_library_folder("a.zip", out, sizeof(out)); assert(!strcmp(out, "/"));
	ciuki_library_folder("/mnt/d/x/y/file.bin", out, 8); assert(!strcmp(out, "/mnt/d/"));

	/* the download log: newest first, bounded, removable */
	ciuki_download_log_add(&log, "a.zip", "/Documents/a.zip", 10, 1, CIUKI_DL_SAVED);
	ciuki_download_log_add(&log, "b.zip", "/Documents/b.zip", 20, 2, CIUKI_DL_FAILED);
	ciuki_download_log_add(&log, "c.zip", "/Documents/c.zip", 30, 3, CIUKI_DL_CANCELLED);
	assert(log.count == 3 && !strcmp(log.row[0].title, "c.zip") && !strcmp(log.row[2].title, "a.zip"));
	ciuki_download_log_remove(&log, 1);
	assert(log.count == 2 && !strcmp(log.row[1].title, "a.zip"));
	ciuki_download_log_remove(&log, 7);
	assert(log.count == 2);
	for (unsigned i = 0; i < CIUKI_DOWNLOAD_LOG + 8; i++) {
		char name[32];
		snprintf(name, sizeof(name), "f%u", i);
		ciuki_download_log_add(&log, name, "/Documents/x", i, i, CIUKI_DL_SAVED);
	}
	char newest[32], oldest[32];
	snprintf(newest, sizeof(newest), "f%u", CIUKI_DOWNLOAD_LOG + 7);
	assert(log.count == CIUKI_DOWNLOAD_LOG && !strcmp(log.row[0].title, newest) && !strcmp(log.row[CIUKI_DOWNLOAD_LOG - 1].title, "f8"));
	(void) oldest;
	ciuki_download_log_clear(&log);
	assert(!log.count);
	/* state names */
	assert(!strcmp(ciuki_download_state_name(CIUKI_DL_SAVED), "Saved"));
	assert(!strcmp(ciuki_download_state_name(CIUKI_DL_FAILED), "Failed"));
	assert(!strcmp(ciuki_download_state_name(CIUKI_DL_CANCELLED), "Canceled"));
	assert(!strcmp(ciuki_download_state_name(CIUKI_DL_RUNNING), "Downloading") && !strcmp(ciuki_download_state_name(CIUKI_DL_READY), "Ready to save"));
	assert(!strcmp(ciuki_download_state_name(CIUKI_DL_FLUSHING), "Saving"));
	assert(!ciuki_download_live(CIUKI_DL_SAVED) && !ciuki_download_live(CIUKI_DL_FAILED) && !ciuki_download_live(CIUKI_DL_CANCELLED));
	assert(ciuki_download_live(CIUKI_DL_RUNNING) && ciuki_download_live(CIUKI_DL_READY) && ciuki_download_live(CIUKI_DL_FLUSHING));
	unit_library_more();
	/* the shared word rule */
	assert(ciuki_text_matches("", "x", NULL) && ciuki_text_matches(NULL, "x", NULL));
	assert(ciuki_text_matches("big dog", "https://b.test/dog", "Big") && !ciuki_text_matches("big cat", "https://b.test/dog", "Big"));
	assert(!ciuki_text_matches("x", NULL, NULL));
}


/* bookmark tree rows, rows of downloads in progress, the profile file of finished downloads */
static void unit_library_more(void)
{
	struct ciuki_library *lib = ciuki_library_new(CIUKI_LIB_BOOKMARKS, NULL);
	assert(lib);
	/* the tree as it is: a folder, its two addresses, a folder inside it, an address at the top */
	assert(ciuki_library_add_node(lib, "", "Projects", 0, -1, 0, 1) == 1);
	assert(ciuki_library_add_node(lib, "https://a.test/", "A", 1, 0, 1, 0) == 1);
	assert(ciuki_library_add_node(lib, "https://b.test/", "", 2, 0, 1, 0) == 1);
	assert(ciuki_library_add_node(lib, "", "Reading", 3, 0, 1, 1) == 1);
	assert(ciuki_library_add_node(lib, "https://c.test/", "C", 4, 3, 2, 0) == 1);
	assert(ciuki_library_add_node(lib, "https://d.test/", "D", 5, -1, 0, 0) == 1);
	assert(ciuki_library_add_node(lib, "", "No address", 6, -1, 0, 0) == 0);		/* an address node needs an address */
	assert(lib->count == 6 && lib->row[0].folder && !lib->row[1].folder && lib->row[4].parent == 3 && lib->row[4].key == 4);
	ciuki_library_format(lib, NOW, 0);
	assert(!strcmp(lib->name[0], "Projects") && !strcmp(lib->name[1], "  A") && !strcmp(lib->name[2], "  https://b.test/"));
	assert(!strcmp(lib->name[4], "    C") && !strcmp(lib->name[5], "D"));
	/* depth beyond the indentation room is capped, never overflowing the name */
	ciuki_library_reset(lib, CIUKI_LIB_BOOKMARKS, NULL);
	char long_title[CIUKI_LIBRARY_TITLE + 40];
	memset(long_title, 'x', sizeof(long_title) - 1);
	long_title[sizeof(long_title) - 1] = 0;
	assert(ciuki_library_add_node(lib, "https://e.test/", long_title, 9, -1, 200, 0) == 1 && lib->row[0].depth == 8);
	ciuki_library_format(lib, NOW, 0);
	assert(strlen(lib->name[0]) == 16 + CIUKI_LIBRARY_TITLE - 1);
	/* a search lists the matching addresses and folders flat, whatever their depth */
	ciuki_library_reset(lib, CIUKI_LIB_BOOKMARKS, "read c");
	assert(ciuki_library_add_node(lib, "", "Reading", 3, 0, 1, 1) == 0);		/* every word must match */
	ciuki_library_reset(lib, CIUKI_LIB_BOOKMARKS, "read");
	assert(ciuki_library_add_node(lib, "", "Reading", 3, 0, 1, 1) == 1 && ciuki_library_add_node(lib, "https://c.test/", "C", 4, 3, 2, 0) == 0);
	assert(lib->row[0].depth == 0 && lib->row[0].key == 3 && lib->row[0].parent == 0);
	ciuki_library_reset(lib, CIUKI_LIB_BOOKMARKS, NULL);
	for (unsigned i = 0; i < CIUKI_LIBRARY_MAX; i++)
		assert(ciuki_library_add_node(lib, "https://f.test/", "F", (int) i, -1, 0, 0) == 1);
	assert(ciuki_library_add_node(lib, "https://f.test/", "F", 512, -1, 0, 0) == -1 && lib->skipped == 1);

	/* downloads in progress: percent when the size is known, size received so far */
	ciuki_library_reset(lib, CIUKI_LIB_DOWNLOADS, NULL);
	assert(ciuki_library_add_live(lib, "big.iso", 4400000, 12900000, CIUKI_DL_RUNNING, 2) == 1);
	assert(ciuki_library_add_live(lib, "stream.bin", 1536, 0, CIUKI_DL_RUNNING, 0) == 1);
	assert(ciuki_library_add_live(lib, "done.zip", 5u * 1024 * 1024, 5u * 1024 * 1024, CIUKI_DL_READY, 1) == 1);
	assert(ciuki_library_add_live(lib, "copy.bin", 2048, 0, CIUKI_DL_FLUSHING, 3) == 1);
	assert(ciuki_library_add_live(lib, "over.bin", 10, 5, CIUKI_DL_RUNNING, 3) == 1);		/* more than announced: 100% */
	assert(lib->row[0].key == 2 && lib->row[0].total == 12900000 && lib->row[0].parent == -1);
	ciuki_library_format(lib, NOW, 0);
	assert(!strcmp(lib->cell[0][0], "Downloading 34%") && !strcmp(lib->cell[0][1], "4.1 MB"));
	assert(!strcmp(lib->cell[1][0], "Downloading") && !strcmp(lib->cell[1][1], "1.5 KB"));
	assert(!strcmp(lib->cell[2][0], "Ready to save") && !strcmp(lib->cell[3][0], "Saving") && !strcmp(lib->cell[4][0], "Downloading 100%"));
	ciuki_library_reset(lib, CIUKI_LIB_DOWNLOADS, "iso");
	assert(ciuki_library_add_live(lib, "big.iso", 1, 2, CIUKI_DL_RUNNING, 0) == 1 && ciuki_library_add_live(lib, "x.zip", 1, 2, CIUKI_DL_RUNNING, 0) == 0);
	free(lib);

	/* the profile file Downloads.lst: written, read back, hardened against what a file can hold */
	struct ciuki_download_log *log = calloc(1, sizeof(*log)), *back = calloc(1, sizeof(*back));
	assert(log && back);
	ciuki_download_log_add(log, "old.txt", "/Documents/old.txt", 10, 1000, CIUKI_DL_SAVED);
	ciuki_download_log_add(log, "tab\there.txt", "/Documents/new\nline", 20, 2000, CIUKI_DL_FAILED);
	ciuki_download_log_add(log, "gone.zip", "", 30, 3000, CIUKI_DL_CANCELLED);
	log->row[0].state = CIUKI_DL_RUNNING;		/* a download in progress is never written */
	ciuki_download_log_add(log, "new.zip", "/Documents/new.zip", 40, 4000, CIUKI_DL_SAVED);
	FILE *f = tmpfile();
	assert(f && !ciuki_download_log_write(log, f));
	rewind(f);
	assert(ciuki_download_log_read(back, f) == 3 && back->count == 3);
	assert(!strcmp(back->row[0].title, "new.zip") && back->row[0].bytes == 40 && back->row[0].when == 4000 && back->row[0].state == CIUKI_DL_SAVED);
	assert(!strcmp(back->row[1].title, "tab here.txt") && !strcmp(back->row[1].url, "/Documents/new line") && back->row[1].state == CIUKI_DL_FAILED);
	assert(!strcmp(back->row[2].title, "old.txt") && back->row[2].state == CIUKI_DL_SAVED && back->row[2].key == -1);
	fclose(f);
	/* the full list survives a round trip in its order */
	ciuki_download_log_clear(log);
	for (unsigned i = 0; i < CIUKI_DOWNLOAD_LOG; i++) {
		char name[32];
		snprintf(name, sizeof(name), "f%u", i);
		ciuki_download_log_add(log, name, "/Documents/x", i, i + 1, CIUKI_DL_SAVED);
	}
	f = tmpfile();
	assert(f && !ciuki_download_log_write(log, f));
	rewind(f);
	assert(ciuki_download_log_read(back, f) == CIUKI_DOWNLOAD_LOG);
	for (unsigned i = 0; i < CIUKI_DOWNLOAD_LOG; i++)
		assert(!strcmp(back->row[i].title, log->row[i].title) && back->row[i].when == log->row[i].when);
	fclose(f);
	/* bad files: wrong header, lines that do not parse, a line too long, a state out of range, no name */
	static const char *const bad[] = {
		"", "Other 1\n", "CiukiDownloads 2\n0\t1\t2\ta\tb\n",
	};
	for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
		f = tmpfile();
		assert(f && fputs(bad[i], f) >= 0);
		rewind(f);
		assert(ciuki_download_log_read(back, f) == -1 && back->count == 0);
		fclose(f);
	}
	f = tmpfile();
	assert(f);
	fputs("CiukiDownloads 1\n", f);
	fputs("0\t5\t6\tok.txt\t/Documents/ok.txt\n", f);
	fputs("9\t5\t6\tstate.txt\t/x\n", f);			/* state out of range */
	fputs("0\tx\t6\ttime.txt\t/x\n", f);			/* not a number */
	fputs("0\t5\t6\t\t/x\n", f);				/* no name */
	fputs("0\t5\t6\tshort.txt\n", f);			/* a field missing */
	fputs("0\t5\t6\ttoo\tmany\tfields\n", f);		/* a tab in the path */
	fputs("0\t99999999999999999999\t6\tbig.txt\t/x\n", f);	/* beyond 2^48 */
	fputs("1\t7\t8\tfailed.txt\t\n", f);
	rewind(f);
	assert(ciuki_download_log_read(back, f) == 2 && !strcmp(back->row[0].title, "ok.txt") && !strcmp(back->row[1].title, "failed.txt"));
	fclose(f);
	f = tmpfile();
	assert(f);
	fputs("CiukiDownloads 1\n0\t1\t2\tbefore.txt\t/a\n", f);
	for (unsigned i = 0; i < CIUKI_DOWNLOAD_LINE + 40; i++)
		fputc('x', f);
	fputs("\n0\t1\t2\tafter.txt\t/b\n", f);			/* nothing after a line that long is trusted */
	rewind(f);
	assert(ciuki_download_log_read(back, f) == 1 && !strcmp(back->row[0].title, "before.txt"));
	fclose(f);
	f = tmpfile();
	assert(f);
	fputs("CiukiDownloads 1\n0\t1\t2\tcut.txt\t/a", f);		/* no newline at the end: cut off */
	rewind(f);
	assert(ciuki_download_log_read(back, f) == 0);
	fclose(f);
	f = tmpfile();
	assert(f);
	fputs("CiukiDownloads 1\n", f);
	for (unsigned i = 0; i < CIUKI_DOWNLOAD_LOG + 20; i++)
		fprintf(f, "0\t%u\t1\tn%u.txt\t/x\n", i + 1, i);
	rewind(f);
	assert(ciuki_download_log_read(back, f) == CIUKI_DOWNLOAD_LOG && !strcmp(back->row[0].title, "n0.txt"));	/* bounded, order kept */
	fclose(f);
	free(log);
	free(back);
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

static void fill_library(struct ciuki_library *lib)
{
	if (lib->page == CIUKI_LIB_BOOKMARKS) {
		/* the hotlist as a tree: two folders (one inside the other) and addresses at both levels */
		ciuki_library_add_node(lib, "", "CiukiOS", 0, -1, 0, 1);
		ciuki_library_add_node(lib, "https://www.alcybercloud.it/it", "Alcyber Cloud", 1, 0, 1, 0);
		ciuki_library_add_node(lib, "https://www.alcybercloud.it/it/progetti/ciukios", "", 2, 0, 1, 0);
		ciuki_library_add_node(lib, "", "Reading", 3, -1, 0, 1);
		ciuki_library_add_node(lib, "https://en.wikipedia.org/wiki/Dog", "Dog - Wikipedia", 4, 3, 1, 0);
		ciuki_library_add_node(lib, "", "Languages", 5, 3, 1, 1);
		ciuki_library_add_node(lib, "https://www.rust-lang.org/", "Rust Programming Language", 6, 5, 2, 0);
		ciuki_library_add_node(lib, "https://www.example.org/", "Example Domain", 7, -1, 0, 0);
	} else if (lib->page == CIUKI_LIB_HISTORY) {
		ciuki_library_add(lib, "https://www.alcybercloud.it/it/progetti", "Progetti", NOW - 600, 0, 0);
		ciuki_library_add(lib, "https://en.wikipedia.org/wiki/Dog", "Dog - Wikipedia", NOW - 3 * 3600, 0, 0);
		ciuki_library_add(lib, "https://www.example.org/", "Example Domain", NOW - 18 * 3600, 0, 0);
		ciuki_library_add(lib, "https://example.net/docs/dog-care", "", NOW - 3 * 86400, 0, 0);
		ciuki_library_add(lib, "https://www.rust-lang.org/", "Rust Programming Language", NOW - 12 * 86400, 0, 0);
	} else if (lib->page == CIUKI_LIB_DOWNLOADS) {
		/* in progress first, then the finished ones */
		ciuki_library_add_live(lib, "ciukios-beta.iso", 4400000, 12900000, CIUKI_DL_RUNNING, 0);
		ciuki_library_add_live(lib, "notes-archive.zip", 5u * 1024 * 1024, 5u * 1024 * 1024, CIUKI_DL_READY, 1);
		ciuki_library_add(lib, "/Documents/ciukios.img.zip", "ciukios.img.zip", NOW - 120, 12902400, CIUKI_DL_SAVED);
		ciuki_library_add(lib, "/Documents/notes.txt", "notes.txt", NOW - 7200, 1536, CIUKI_DL_SAVED);
		ciuki_library_add(lib, "/Documents/big.iso", "big.iso", NOW - 9000, 0, CIUKI_DL_FAILED);
		ciuki_library_add(lib, "/Documents/photo.png", "photo.png", NOW - 86400 - 60, 0, CIUKI_DL_CANCELLED);
	}
}

static void library_frame(int w, int h, const char *name, const char *path)
{
	struct ciuki_tabs t;
	struct ciuki_library *lib;
	enum ciuki_library_page page = !strcmp(name, "lib-bookmarks") || !strcmp(name, "lib-move") ? CIUKI_LIB_BOOKMARKS :
			!strcmp(name, "lib-downloads") ? CIUKI_LIB_DOWNLOADS : CIUKI_LIB_HISTORY;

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
	ciuki_chrome_ui_layout(ui, w, h, 1, 0);
	ciuki_chrome_ui_set_tabs(ui, &t);
	lib = ciuki_library_new(page, !strcmp(name, "lib-empty") ? "zzz" : NULL);
	assert(lib);
	if (strcmp(name, "lib-empty"))
		fill_library(lib);
	assert(!ciuki_chrome_ui_library_open(ui, lib, NOW, 0));
	assert(ciuki_chrome_ui_library_open(ui, lib, NOW, 0) == -1);	/* one dialog at a time */
	if (lib->count)
		assert(ciuki_chrome_ui_library_row(ui) == 0);
	else
		assert(ciuki_chrome_ui_library_row(ui) == -1);
	if (!strcmp(name, "lib-move")) {
		/* a row cut and a drag in progress: Paste is enabled, the folder under the pointer is the drop target */
		ciuki_chrome_ui_library_set_cut(ui, lib, 1);
		ui->dialog.items[7].drop_hot = 4;				/* row 3, one based */
		du_invalidate(ui, ui->dialog.box);
	}
	du_render(ui);
	assert(pixels[(size_t) w * h] == 0x5a5a5a5au);
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(pixels, 4, (size_t) w * h, f) == (size_t) w * h);
	fclose(f);
	free(lib);
}

/* a 32x32 RGBA picture (a disc of one colour on a transparent ground, a light spot in it) reduced to the tab's 16x16 icon */
static void make_icon(struct ciuki_tab *tab, unsigned red, unsigned green, unsigned blue)
{
	uint8_t rgba[32 * 32 * 4];
	for (int y = 0; y < 32; y++)
		for (int x = 0; x < 32; x++) {
			int dx = 2 * x - 31, dy = 2 * y - 31, inside = dx * dx + dy * dy <= 30 * 30, spot = (dx + 14) * (dx + 14) + (dy + 14) * (dy + 14) <= 10 * 10;
			uint8_t *p = rgba + (y * 32 + x) * 4;
			p[0] = (uint8_t) (spot ? 255 : red);
			p[1] = (uint8_t) (spot ? 255 : green);
			p[2] = (uint8_t) (spot ? 255 : blue);
			p[3] = inside ? 255 : 0;
		}
	assert(!ciuki_tab_icon_set(tab, rgba, 32, 32, 32 * 4, 0));
}

static void scenario(int w, int h, const char *name, const char *path)
{
	if (!strncmp(name, "lib-", 4)) {
		library_frame(w, h, name, path);
		return;
	}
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
	if (!strcmp(name, "many")) {
		static const char *const titles[] = { "Dog - Wikipedia", "Rust Programming Language", "A very long page title that has to be cut with an ellipsis",
			"Progetti", "Servizi", "CiukiOS", "Example" };
		for (unsigned i = 0; i < 7; i++) {
			char url[64];
			snprintf(url, sizeof(url), "https://site%u.test/", i);
			ciuki_tabs_open(&t, url);
			ciuki_tabs_update(&t, i + 1, NULL, titles[i], NULL);
		}
		ciuki_tabs_select(&t, 2);
	} else if (!strcmp(name, "unloaded") || !strcmp(name, "icons")) {
		/* a strip with two unloaded tabs (dimmed titles; with page icons in "icons", dimmed too) and the second tab shown */
		ciuki_tabs_open(&t, "https://en.wikipedia.org/wiki/Dog");
		ciuki_tabs_update(&t, 1, NULL, "Dog - Wikipedia", NULL);
		ciuki_tabs_open(&t, "https://www.rust-lang.org/");
		ciuki_tabs_update(&t, 2, NULL, "Rust Programming Language", NULL);
		ciuki_tabs_open(&t, "https://ciuki.example/");
		ciuki_tabs_update(&t, 3, NULL, "CiukiOS", NULL);
		for (unsigned i = 0; i < 4; i++)
			t.tab[i].handle = (void *) 1;
		ciuki_tabs_select(&t, 1);
		if (!strcmp(name, "icons")) {
			make_icon(&t.tab[0], 30, 110, 200);
			make_icon(&t.tab[1], 190, 60, 40);
			make_icon(&t.tab[2], 40, 150, 60);
			make_icon(&t.tab[3], 120, 60, 170);
		}
		ciuki_tabs_unloaded(&t, 2);
		ciuki_tabs_unloaded(&t, 3);
	} else if (strcmp(name, "single")) {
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
	if (!strcmp(name, "many")) {
		/* the pointer rests on the close box of the fourth tab */
		struct du_widget *tabs = du_get(ui, TABS);
		int width = (tabs->box.w - 6) / 8;
		struct ciuki_input_event move = { .type = CIUKI_INPUT_MOTION, .value = tabs->box.x + 2 + 3 * width + width - 10, .value2 = tabs->box.y + 8 };
		if (width > CIUKI_CHROME_TAB_MAX_W)
			width = CIUKI_CHROME_TAB_MAX_W;
		move.value = tabs->box.x + 2 + 3 * width + width - 10;
		du_input(ui, &move);
		assert(tabs->value == 4);
	}
	du_render(ui);
	assert(pixels[(size_t) w * h] == 0x5a5a5a5au);
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(pixels, 4, (size_t) w * h, f) == (size_t) w * h);
	fclose(f);
}

/* ---- interaction: the events the chrome receives ---------------------------- */
static struct du_event seen[64], panel[64];
static unsigned seen_count, panel_count;
static uint64_t clock_ns;
static void collect(struct du_ui *u, const struct du_event *e, void *arg)
{
	(void) u; (void) arg;
	assert(seen_count < 64);
	seen[seen_count++] = *e;
}
static void collect_panel(struct du_ui *u, const struct du_event *e, void *arg)
{
	(void) u; (void) arg;
	assert(panel_count < 64);
	panel[panel_count++] = *e;
}
static void feed(int type, int code, int value, int value2)
{
	struct ciuki_input_event e = { .type = (uint32_t) type, .code = code, .value = value, .value2 = value2, .monotonic_ns = clock_ns += 10000000ull };
	du_input(ui, &e);
}
static void key(int code) { feed(CIUKI_INPUT_KEY, code, 1, 0); feed(CIUKI_INPUT_KEY, code, 0, 0); }
static void click(int x, int y, int button)
{
	feed(CIUKI_INPUT_MOTION, 0, x, y);
	feed(CIUKI_INPUT_BUTTON, button, 1, 0);
	feed(CIUKI_INPUT_BUTTON, button, 0, 0);
	clock_ns += 700000000ull;
}
static struct du_rect centre(struct du_rect r) { return (struct du_rect){ r.x + r.w / 2, r.y + r.h / 2, 0, 0 }; }

static void interact(void)
{
	enum { W = 800, H = 600 };
	struct ciuki_tabs t;
	struct ciuki_library *lib;
	struct du_widget *tabs, *list;
	struct du_dialog *d;
	int closer;

	pixels = calloc((size_t) W * H + 1, 4);
	ui = calloc(1, sizeof(*ui));
	assert(pixels && ui);
	du_init(ui, pixels, W, H);
	ui->event = collect;
	ui->focused_window = 1;
	ciuki_chrome_ui_build(ui);
	ciuki_tabs_init(&t, "https://a.test/");
	for (unsigned i = 1; i < 4; i++)
		ciuki_tabs_open(&t, "https://b.test/");
	ciuki_tabs_select(&t, 1);
	ciuki_chrome_ui_layout(ui, W, H, 1, 0);
	ciuki_chrome_ui_set_tabs(ui, &t);
	tabs = du_get(ui, TABS);
	du_render(ui);

	/* a click on a tab selects it; a click on its close box asks to close it; hover marks the box */
	int width = (tabs->box.w - 6) / 4 > CIUKI_CHROME_TAB_MAX_W ? CIUKI_CHROME_TAB_MAX_W : (tabs->box.w - 6) / 4;
	int x2 = tabs->box.x + 2 + 2 * width + 20, y = tabs->box.y + 8;
	assert(du_tabs_hit(tabs, x2, y) == 2 && du_tabs_close_hit(tabs, x2, y) == -1);
	click(x2, y, 1);
	assert(seen_count == 1 && seen[0].type == DU_EV_SELECT && seen[0].id == TABS && seen[0].index == 2);
	closer = tabs->box.x + 2 + 3 * width + width - 8;
	assert(du_tabs_hit(tabs, closer, y) == 3 && du_tabs_close_hit(tabs, closer, y) == 3);
	feed(CIUKI_INPUT_MOTION, 0, closer, y);
	assert(tabs->value == 4);
	feed(CIUKI_INPUT_MOTION, 0, x2, y);
	assert(tabs->value == 0);
	click(closer, y, 1);
	assert(seen_count == 2 && seen[1].type == DU_EV_CANCEL && seen[1].id == TABS && seen[1].index == 3);
	assert(tabs->active == 2);			/* closing does not select; the chrome decides */
	assert(du_tabs_hit(tabs, tabs->box.x + 2 + 4 * width + 4, y) == -1);

	/* the Library panel: the events its controls send */
	lib = ciuki_library_new(CIUKI_LIB_BOOKMARKS, NULL);
	assert(lib);
	fill_library(lib);
	assert(!ciuki_chrome_ui_library_open(ui, lib, NOW, 0));
	d = &ui->dialog;
	d->changed = collect_panel;
	d->sheet_ctx = lib;
	du_render(ui);
	assert(d->focus == 6);				/* the search field has the focus: typing filters at once */
	list = &d->items[7];
	assert(list->count == 8 && list->kind == DU_LISTVIEW && !d->items[9].hidden);
	/* bookmarks: Open, Open in new tab, Add this page, New folder, Rename, Cut, Paste, Sort by name, Sort by address, Remove
	 * (stacked in that order); no Clear list, no Show in folder, no Delete file */
	assert(!d->items[8].hidden && !d->items[9].hidden && !d->items[15].hidden && !d->items[16].hidden && !d->items[17].hidden && !d->items[10].hidden);
	assert(!d->items[18].hidden && !d->items[19].hidden && !d->items[20].hidden && !d->items[21].hidden && d->items[22].hidden);
	assert(d->items[11].hidden && d->items[12].hidden);
	assert(d->items[9].box.y == d->items[8].box.y + 30 && d->items[15].box.y == d->items[8].box.y + 60 && d->items[16].box.y == d->items[8].box.y + 90);
	assert(d->items[17].box.y == d->items[8].box.y + 120 && d->items[18].box.y == d->items[8].box.y + 150 && d->items[19].box.y == d->items[8].box.y + 180);
	assert(d->items[20].box.y == d->items[8].box.y + 210 && d->items[21].box.y == d->items[8].box.y + 240 && d->items[10].box.y == d->items[8].box.y + 270);
	/* the last button ends inside the panel's list area */
	assert(d->items[10].box.y + d->items[10].box.h <= list->box.y + list->box.h + 30);
	/* Cut needs a row, Paste needs something cut, the sorts need two rows or more */
	assert(!d->items[18].disabled && d->items[19].disabled && !d->items[20].disabled && !d->items[21].disabled);
	assert(!strcmp(d->items[18].text, "C&ut") && !strcmp(d->items[19].text, "&Paste") && !strcmp(d->items[20].text, "Sort by na&me") && !strcmp(d->items[21].text, "Sort by a&ddress"));
	ciuki_chrome_ui_library_set_cut(ui, lib, 1);
	assert(!d->items[19].disabled);
	ciuki_chrome_ui_library_set_cut(ui, lib, 0);
	assert(d->items[19].disabled);
	/* the rows are an internal drag source and target; the other pages do not drag */
	assert(list->file_drag == DU_FILE_DRAG_INTERNAL);
	/* the tree: folders and their contents, indented, with an icon for each */
	assert(!strcmp(list->items[0].text[0], "CiukiOS") && !strcmp(list->items[1].text[0], "  Alcyber Cloud") && !strcmp(list->items[6].text[0], "    Rust Programming Language"));
	assert(list->items[0].icon16 && list->items[1].icon16 && list->items[0].icon16 != list->items[1].icon16);
	/* a folder selected: Open and Open in new tab are off, Remove names the folder; an address: the other way round */
	assert(d->items[8].disabled && d->items[9].disabled && !d->items[17].disabled && !d->items[15].disabled && !d->items[16].disabled);
	assert(!strcmp(d->items[10].text, "&Remove folder") && !strcmp(d->items[17].text, "Re&name"));
	list->active = 1;
	ciuki_chrome_ui_library_sync(ui, lib);
	assert(!d->items[8].disabled && !d->items[9].disabled && !strcmp(d->items[10].text, "&Remove bookmark"));
	list->active = 0;
	ciuki_chrome_ui_library_sync(ui, lib);

	key(0x20);					/* d */
	assert(panel_count == 1 && panel[0].type == DU_EV_CHANGE && panel[0].id == LIB_SEARCH);
	assert(!strcmp(ciuki_chrome_ui_library_query(ui), "d"));
	/* a row: select, open (double click), and the Open button */
	struct du_rect row = centre(du_list_row(list, 1));
	click(row.x, row.y, 1);
	assert(panel[panel_count - 1].type == DU_EV_SELECT && panel[panel_count - 1].id == LIB_LIST && panel[panel_count - 1].index == 1);
	assert(ciuki_chrome_ui_library_row(ui) == 1);
	feed(CIUKI_INPUT_MOTION, 0, row.x, row.y);
	feed(CIUKI_INPUT_BUTTON, 1, 1, 0);
	feed(CIUKI_INPUT_BUTTON, 1, 0, 0);
	feed(CIUKI_INPUT_BUTTON, 1, 1, 0);
	feed(CIUKI_INPUT_BUTTON, 1, 0, 0);
	assert(panel[panel_count - 1].type == DU_EV_OPEN && panel[panel_count - 1].id == LIB_LIST && panel[panel_count - 1].index == 1);
	ciuki_chrome_ui_library_sync(ui, lib);		/* the glue does this when the selection changes */
	struct du_rect open = centre(d->items[8].box);
	click(open.x, open.y, 1);
	assert(panel[panel_count - 1].type == DU_EV_ACTIVATE && panel[panel_count - 1].id == LIB_OPEN);

	/* a row dragged onto another: the drag starts, the row under the pointer is the drop target (drop_hot, row + 1),
	 * the release reports it; onto empty space it reports -1; a press without a move is only a click */
	{
		struct du_rect from = centre(du_list_row(list, 1)), onto = centre(du_list_row(list, 3));
		struct du_rect below = { list->box.x + 40, list->box.y + list->box.h - 6, 0, 0 };
		unsigned base = panel_count;
		click(from.x, from.y, 1);
		assert(panel[panel_count - 1].type != DU_EV_DRAG);
		feed(CIUKI_INPUT_MOTION, 0, from.x, from.y);
		feed(CIUKI_INPUT_BUTTON, 1, 1, 0);
		feed(CIUKI_INPUT_MOTION, 0, from.x + 2, from.y);				/* inside the 4 pixel square: no drag yet */
		assert(list->drop_hot == 0);
		feed(CIUKI_INPUT_MOTION, 0, onto.x, onto.y);
		assert(panel[panel_count - 1].type == DU_EV_DRAG && panel[panel_count - 1].id == LIB_LIST && panel[panel_count - 1].key == 1 && panel[panel_count - 1].index == 1);
		feed(CIUKI_INPUT_MOTION, 0, onto.x, onto.y + 1);
		assert(list->drop_hot == 4);							/* row 3, one based */
		unsigned before_release = panel_count;
		feed(CIUKI_INPUT_BUTTON, 1, 0, 0);
		assert(panel_count == before_release + 1 && panel[panel_count - 1].type == DU_EV_DRAG && panel[panel_count - 1].key == DU_DRAG_DROP && panel[panel_count - 1].index == 3);
		assert(list->drop_hot == 0);
		/* dropped on no row */
		feed(CIUKI_INPUT_MOTION, 0, from.x, from.y);
		feed(CIUKI_INPUT_BUTTON, 1, 1, 0);
		feed(CIUKI_INPUT_MOTION, 0, below.x, below.y - 60);
		feed(CIUKI_INPUT_MOTION, 0, below.x, below.y);
		feed(CIUKI_INPUT_BUTTON, 1, 0, 0);
		assert(panel[panel_count - 1].type == DU_EV_DRAG && panel[panel_count - 1].key == DU_DRAG_DROP && panel[panel_count - 1].index == (du_list_hit(list, below.x, below.y)));
		assert(panel_count > base);
		clock_ns += 700000000ull;
	}
	/* a column header sorts: Name and Address each report their column */
	{
		int found = 0;
		for (int hy = list->box.y; hy < list->box.y + 24 && !found; hy++)
			for (int hx = list->box.x; hx < list->box.x + list->box.w && !found; hx++) {
				int col = du_header_hit(list, hx, hy);
				if (col >= 0) {
					unsigned before = panel_count;
					click(hx, hy, 1);
					assert(panel_count > before && panel[panel_count - 1].type == DU_EV_SORT && panel[panel_count - 1].index == col);
					found = 1;
				}
			}
		assert(found);
	}
	/* the Library tabs switch pages; the buttons follow the page */
	int tab_x = 0;
	for (int x = d->items[4].box.x; x < d->items[4].box.x + d->items[4].box.w; x++)
		if (du_tabs_hit(&d->items[4], x, d->items[4].box.y + 8) == 2) { tab_x = x; break; }
	assert(tab_x);
	click(tab_x, d->items[4].box.y + 8, 1);
	assert(panel[panel_count - 1].type == DU_EV_SELECT && panel[panel_count - 1].id == LIB_TABS && panel[panel_count - 1].index == 2);
	ciuki_library_reset(lib, CIUKI_LIB_DOWNLOADS, "");
	fill_library(lib);
	ciuki_chrome_ui_library_fill(ui, lib, NOW, 0, 0);
	/* downloads: Open, Show in folder, Remove / Cancel, Delete file, Clear list; the bookmark buttons are gone, the rows do not drag */
	assert(list->count == 6 && d->items[9].hidden && !d->items[11].hidden && !d->items[12].hidden && d->items[15].hidden && d->items[16].hidden && d->items[17].hidden);
	assert(d->items[18].hidden && d->items[19].hidden && d->items[20].hidden && d->items[21].hidden && !d->items[22].hidden && list->file_drag == 0);
	assert(list->column_count == 4 && !strcmp(list->items[0].text[1], "Downloading 34%") && !strcmp(list->items[0].text[2], "4.1 MB"));
	assert(!strcmp(list->items[1].text[1], "Ready to save") && !strcmp(list->items[2].text[1], "Saved") && !strcmp(list->items[2].text[2], "12.3 MB"));
	assert(!strcmp(list->items[4].text[1], "Failed") && !list->items[4].text[2][0]);
	/* a download in progress is cancelled, not removed; Open and Show in folder need a saved file */
	assert(!strcmp(d->items[10].text, "&Cancel download") && d->items[8].disabled && d->items[12].disabled && !d->items[10].disabled && !d->items[11].disabled);
	list->active = 2;
	ciuki_chrome_ui_library_sync(ui, lib);
	assert(!strcmp(d->items[10].text, "&Remove from list") && !d->items[8].disabled && !d->items[12].disabled);
	/* Delete file is for a saved file only: a running download, one ready to save and a failed one have none */
	assert(!d->items[22].disabled && !strcmp(d->items[22].text, "&Delete file"));
	list->active = 4;
	ciuki_chrome_ui_library_sync(ui, lib);
	assert(d->items[8].disabled && d->items[12].disabled && !d->items[10].disabled && d->items[22].disabled);
	list->active = 0;
	ciuki_chrome_ui_library_sync(ui, lib);
	assert(d->items[22].disabled);
	list->active = 1;
	ciuki_chrome_ui_library_sync(ui, lib);
	assert(d->items[22].disabled);
	/* Clear list needs a finished download; a list of running ones only has none */
	ciuki_library_reset(lib, CIUKI_LIB_DOWNLOADS, "");
	ciuki_library_add_live(lib, "only.bin", 1, 2, CIUKI_DL_RUNNING, 0);
	ciuki_chrome_ui_library_fill(ui, lib, NOW, 0, 0);
	assert(d->items[11].disabled && !d->items[10].disabled);
	/* the buttons are stacked without gaps: Open, Show in folder, Remove, Delete file, Clear list */
	assert(d->items[12].box.y == d->items[8].box.y + 30 && d->items[10].box.y == d->items[8].box.y + 60);
	assert(d->items[22].box.y == d->items[8].box.y + 90 && d->items[11].box.y == d->items[8].box.y + 120);
	/* Esc closes the panel with the Close button's answer */
	key(DU_KEY_ESC);
	assert(!ui->dialog.kind);
	assert(seen[seen_count - 1].type == DU_EV_DIALOG && seen[seen_count - 1].id == LIBRARY_DIALOG && seen[seen_count - 1].index == 0);
	free(lib);
}

/* the darkest pixel (lowest mean of the three channels) inside a rectangle of the frame */
static unsigned darkest(const struct du_rect r, int width)
{
	unsigned least = 255;
	for (int y = r.y; y < r.y + r.h; y++)
		for (int x = r.x; x < r.x + r.w; x++) {
			uint32_t p = pixels[(size_t) y * width + x];
			unsigned mean = (((p >> 16) & 255) + ((p >> 8) & 255) + (p & 255)) / 3;
			if (mean < least)
				least = mean;
		}
	return least;
}

/* an unloaded tab stays in the strip with a dimmed title (Firefox dims an unloaded tab); a loaded one is as before */
static void unit_unloaded_strip(void)
{
	enum { W = 800, H = 600 };
	struct ciuki_tabs t;
	pixels = calloc((size_t) W * H + 1, 4);
	ui = calloc(1, sizeof(*ui));
	assert(pixels && ui);
	du_init(ui, pixels, W, H);
	ui->event = ignore;
	ui->focused_window = 1;
	ciuki_chrome_ui_build(ui);
	ciuki_chrome_ui_layout(ui, W, H, 1, 0);
	ciuki_tabs_init(&t, "https://a.test/");
	for (unsigned i = 1; i < 3; i++)
		ciuki_tabs_open(&t, "https://b.test/");
	for (unsigned i = 0; i < 3; i++)
		ciuki_tabs_update(&t, i, NULL, "Same title", NULL);
	ciuki_tabs_select(&t, 0);
	t.tab[2].handle = (void *) 1;
	t.tab[1].handle = (void *) 1;
	t.tab[0].handle = (void *) 1;
	ciuki_chrome_ui_set_tabs(ui, &t);
	struct du_widget *strip = du_get(ui, TABS);
	assert(strip->count == 3 && !strip->items[0].ghost && !strip->items[1].ghost && !strip->items[2].ghost);
	du_render(ui);
	int width = (strip->box.w - 6) / 3 > CIUKI_CHROME_TAB_MAX_W ? CIUKI_CHROME_TAB_MAX_W : (strip->box.w - 6) / 3;
	struct du_rect plain = { strip->box.x + 2 + width + 8, strip->box.y + 4, width - 8 - 20, 14 };
	struct du_rect dim = { strip->box.x + 2 + 2 * width + 8, strip->box.y + 4, width - 8 - 20, 14 };
	unsigned loaded_ink = darkest(plain, W), other_ink = darkest(dim, W);
	assert(loaded_ink == other_ink);		/* same title, both loaded: the same ink */
	/* tab 2 loses its page */
	ciuki_tabs_unloaded(&t, 2);
	ciuki_chrome_ui_set_tabs(ui, &t);
	assert(!strip->items[0].ghost && !strip->items[1].ghost && strip->items[2].ghost && !strcmp(strip->items[2].text[0], "Same title"));
	du_render(ui);
	assert(darkest(plain, W) == loaded_ink);		/* the loaded tab is unchanged */
	assert(darkest(dim, W) > loaded_ink + 40);		/* the unloaded one is paler (the theme's disabled grey) */
	/* loaded again: plain once more */
	t.tab[2].handle = (void *) 1;
	t.tab[2].unloaded = 0;
	ciuki_chrome_ui_set_tabs(ui, &t);
	assert(!strip->items[2].ghost);
	du_render(ui);
	assert(darkest(dim, W) == loaded_ink);
}

/* the page icon of a tab: reduced to 16x16 by averaging, alpha-weighted */
static void unit_tab_icon(void)
{
	static uint8_t big[32 * 32 * 4], small[4 * 4 * 4];
	struct ciuki_tab *t = calloc(1, sizeof(*t));
	assert(t && !t->has_icon);
	/* red left half, blue right half: each icon pixel averages one 2x2 block of one colour */
	for (int y = 0; y < 32; y++)
		for (int x = 0; x < 32; x++) {
			uint8_t *p = big + (y * 32 + x) * 4;
			p[0] = x < 16 ? 255 : 0; p[1] = 0; p[2] = x < 16 ? 0 : 255; p[3] = 255;
		}
	assert(!ciuki_tab_icon_set(t, big, 32, 32, 32 * 4, 0) && t->has_icon);
	for (int y = 0; y < 16; y++)
		for (int x = 0; x < 16; x++)
			assert(t->icon[y * 16 + x] == (x < 8 ? 0xffff0000u : 0xff0000ffu));
	/* a stride wider than the row */
	static uint8_t wide[16 * 16 * 4 * 2];
	for (int y = 0; y < 16; y++)
		for (int x = 0; x < 16; x++) {
			uint8_t *p = wide + y * 16 * 4 * 2 + x * 4;
			p[0] = 10; p[1] = 20; p[2] = 30; p[3] = 255;
		}
	assert(!ciuki_tab_icon_set(t, wide, 16, 16, 16 * 4 * 2, 0) && t->icon[0] == 0xff0a141eu && t->icon[255] == 0xff0a141eu);
	/* a transparent pixel beside an opaque red one: half transparent, still pure red (the colour is alpha-weighted) */
	memset(big, 0, sizeof(big));
	for (int y = 0; y < 32; y++) {
		uint8_t *p = big + (y * 32) * 4;
		p[0] = 255; p[3] = 255;			/* x = 0 red opaque, x = 1 clear (all zero) */
	}
	assert(!ciuki_tab_icon_set(t, big, 32, 32, 32 * 4, 0) && t->icon[0] == 0x80ff0000u && !t->icon[1]);
	/* an opaque bitmap's alpha byte is ignored */
	for (int i = 0; i < 4 * 4; i++) { small[i * 4] = 1; small[i * 4 + 1] = 2; small[i * 4 + 2] = 3; small[i * 4 + 3] = 0; }
	assert(!ciuki_tab_icon_set(t, small, 4, 4, 4 * 4, 1) && t->icon[0] == 0xff010203u && t->icon[255] == 0xff010203u);
	assert(!ciuki_tab_icon_set(t, small, 4, 4, 4 * 4, 0) && t->icon[0] == 0);	/* alpha 0: nothing to show */
	/* a small icon grows by nearest pixel: 2x2 quadrants of four colours */
	static const uint32_t colours[4] = { 0x11223344u, 0x55667788u, 0x99aabbccu, 0xddeeff00u };
	for (int y = 0; y < 2; y++)
		for (int x = 0; x < 2; x++) {
			uint32_t c = colours[y * 2 + x];
			uint8_t *p = small + (y * 2 + x) * 4;
			p[0] = (uint8_t) (c >> 16); p[1] = (uint8_t) (c >> 8); p[2] = (uint8_t) c; p[3] = (uint8_t) (c >> 24);
		}
	assert(!ciuki_tab_icon_set(t, small, 2, 2, 8, 0));
	assert(t->icon[0] == 0x11223344u && t->icon[7] == 0x11223344u && t->icon[8] == 0x55667788u && t->icon[15] == 0x55667788u &&
	       t->icon[8 * 16] == 0x99aabbccu && t->icon[255] == 0xddeeff00u);
	/* refused: empty, too large, a stride under the row, no pixels; the tab is left without an icon */
	assert(ciuki_tab_icon_set(t, big, 0, 4, 16, 0) == -1 && !t->has_icon && !t->icon[0]);
	assert(!ciuki_tab_icon_set(t, small, 2, 2, 8, 0) && t->has_icon);
	assert(ciuki_tab_icon_set(t, big, 4, 1025, 16, 0) == -1 && !t->has_icon);
	assert(ciuki_tab_icon_set(t, big, 1025, 4, 4100, 0) == -1);
	assert(ciuki_tab_icon_set(t, big, 4, 4, 15, 0) == -1);
	assert(ciuki_tab_icon_set(t, NULL, 4, 4, 16, 0) == -1);
	assert(!ciuki_tab_icon_set(t, small, 2, 2, 8, 0) && t->has_icon);
	ciuki_tab_icon_clear(t);
	assert(!t->has_icon && !t->icon[0] && !t->icon[255]);
	/* the icon belongs to the tab: it moves with it and starts empty in a new one */
	struct ciuki_tabs *tabs = calloc(1, sizeof(*tabs));
	assert(tabs);
	ciuki_tabs_init(tabs, "https://a.test/");
	assert(!ciuki_tab_icon_set(&tabs->tab[0], small, 2, 2, 8, 0));
	assert(ciuki_tabs_open(tabs, "https://b.test/") == 1 && !tabs->tab[1].has_icon && tabs->tab[0].has_icon);
	ciuki_tabs_select(tabs, 1);
	(void) ciuki_tabs_close(tabs, 0);
	assert(tabs->count == 1 && !tabs->tab[0].has_icon);
	assert(!ciuki_tab_icon_set(&tabs->tab[0], small, 2, 2, 8, 0));
	(void) ciuki_tabs_open(tabs, "https://c.test/");
	ciuki_tabs_select(tabs, 0);
	tabs->tab[0].handle = (void *) 1;
	ciuki_tabs_unloaded(tabs, 0);
	assert(tabs->tab[0].unloaded && tabs->tab[0].has_icon && tabs->tab[0].icon[0] == 0x11223344u);	/* an unloaded tab keeps its icon */
	free(tabs);
	free(t);
}

/* the strip draws the icon before the title, and dims it with the title of an unloaded tab */
static void unit_icon_strip(void)
{
	enum { W = 800, H = 600 };
	static uint8_t solid[16 * 16 * 4];
	struct ciuki_tabs *t = calloc(1, sizeof(*t));
	pixels = calloc((size_t) W * H + 1, 4);
	ui = calloc(1, sizeof(*ui));
	assert(t && pixels && ui);
	du_init(ui, pixels, W, H);
	ui->event = ignore;
	ui->focused_window = 1;
	ciuki_chrome_ui_build(ui);
	ciuki_chrome_ui_layout(ui, W, H, 1, 0);
	ciuki_tabs_init(t, "https://a.test/");
	for (unsigned i = 1; i < 4; i++)
		ciuki_tabs_open(t, "https://b.test/");
	for (unsigned i = 0; i < 4; i++) {
		ciuki_tabs_update(t, i, NULL, "Same title", NULL);
		t->tab[i].handle = (void *) 1;
	}
	for (int i = 0; i < 16 * 16; i++) { solid[i * 4] = 255; solid[i * 4 + 1] = 0; solid[i * 4 + 2] = 0; solid[i * 4 + 3] = 255; }
	/* tabs 1 and 2 carry the same opaque red icon; tab 3 none */
	assert(!ciuki_tab_icon_set(&t->tab[1], solid, 16, 16, 64, 0) && !ciuki_tab_icon_set(&t->tab[2], solid, 16, 16, 64, 0));
	ciuki_tabs_select(t, 0);
	ciuki_chrome_ui_set_tabs(ui, t);
	struct du_widget *strip = du_get(ui, TABS);
	assert(!strip->items[0].icon16 && strip->items[1].icon16 == t->tab[1].icon && strip->items[2].icon16 == t->tab[2].icon && !strip->items[3].icon16);
	du_render(ui);
	int width = (strip->box.w - 6) / 4 > CIUKI_CHROME_TAB_MAX_W ? CIUKI_CHROME_TAB_MAX_W : (strip->box.w - 6) / 4;
	int at1 = strip->box.x + 2 + width, at2 = strip->box.x + 2 + 2 * width, at3 = strip->box.x + 2 + 3 * width, y = strip->box.y + 11;
	/* the frame is XRGB: the high byte is not part of the colour */
	assert((pixels[(size_t) y * W + at1 + 8 + 8] & 0xffffffu) == 0xff0000u && (pixels[(size_t) y * W + at2 + 8 + 8] & 0xffffffu) == 0xff0000u);	/* the icon, as it is */
	/* the title starts after the icon (3 px of space), without one it starts at the tab's own margin */
	struct du_rect with_icon = { at1 + 8, strip->box.y + 4, 16, 14 }, label_after = { at1 + 8 + 19, strip->box.y + 4, width - 8 - 20 - 19, 14 };
	struct du_rect without = { at3 + 8, strip->box.y + 4, 19, 14 };
	assert(darkest(with_icon, W) < 100 && darkest(label_after, W) < 100 && darkest(without, W) < 100);
	/* tab 2 loses its page: its icon is dimmed with its title, tab 1 is unchanged */
	ciuki_tabs_unloaded(t, 2);
	ciuki_chrome_ui_set_tabs(ui, t);
	assert(strip->items[2].ghost && strip->items[2].icon16 == t->tab[2].icon && !strip->items[1].ghost);
	du_render(ui);
	uint32_t plain_pixel = pixels[(size_t) y * W + at1 + 8 + 8] & 0xffffffu, dim_pixel = pixels[(size_t) y * W + at2 + 8 + 8] & 0xffffffu;
	assert(plain_pixel == 0xff0000u);
	assert(dim_pixel != plain_pixel && ((dim_pixel >> 16) & 255) < 255 && ((dim_pixel >> 16) & 255) > 128 && ((dim_pixel >> 8) & 255) > 60 && (dim_pixel & 255) > 60);	/* halfway to the strip's ground */
	/* loaded again: the icon is plain once more */
	t->tab[2].handle = (void *) 1;
	t->tab[2].unloaded = 0;
	ciuki_chrome_ui_set_tabs(ui, t);
	du_render(ui);
	assert((pixels[(size_t) y * W + at2 + 8 + 8] & 0xffffffu) == 0xff0000u);
	free(t);
}

int main(int argc, char **argv)
{
	if (argc >= 2 && !strcmp(argv[1], "unit")) {
		unit_tabs();
		unit_tab_memory();
		unit_suggest();
		unit_smooth();
		unit_chrome();
		unit_unloaded_strip();
		unit_tab_icon();
		unit_icon_strip();
		puts("chrome_ui unit ok");
		return 0;
	}
	if (argc >= 2 && !strcmp(argv[1], "library")) {
		unit_library();
		puts("chrome_ui library ok");
		return 0;
	}
	if (argc >= 2 && !strcmp(argv[1], "interact")) {
		interact();
		puts("chrome_ui interact ok");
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
