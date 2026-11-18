/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: the tab list of the browser window.
 *
 * A tab keeps what is needed to show its page again: the address, the title
 * and the scroll position. The window shows one tab; switching saves the
 * scroll offset of the tab left and navigates to the address of the tab
 * entered (the page comes from the caches). Pure data, no allocation. */
#ifndef CIUKI_NETSURF_TABS_H
#define CIUKI_NETSURF_TABS_H
#include <stddef.h>

#define CIUKI_TABS_MAX 8
#define CIUKI_TAB_URL 512
#define CIUKI_TAB_TITLE 64

struct ciuki_tab {
	char url[CIUKI_TAB_URL];
	char title[CIUKI_TAB_TITLE];
	int scroll_y;
};

struct ciuki_tabs {
	struct ciuki_tab tab[CIUKI_TABS_MAX];
	unsigned count, active;
};

/** One tab showing \a url (may be NULL or empty: a new tab). */
void ciuki_tabs_init(struct ciuki_tabs *t, const char *url);
/** Open a tab after the active one and activate it; -1 when full. */
int ciuki_tabs_open(struct ciuki_tabs *t, const char *url);
/** Close tab \a i. The tab to the right (else the left) becomes active when
 *  the active one closes; the last tab is not removed, it becomes blank.
 *  Returns the index of the active tab. */
unsigned ciuki_tabs_close(struct ciuki_tabs *t, unsigned i);
/** Activate \a i (ignored when out of range). */
void ciuki_tabs_select(struct ciuki_tabs *t, unsigned i);
/** Next/previous tab, wrapping. Returns the new active index. */
unsigned ciuki_tabs_next(struct ciuki_tabs *t);
unsigned ciuki_tabs_previous(struct ciuki_tabs *t);
/** Record what the tab shows now. NULL arguments keep the value. */
void ciuki_tabs_update(struct ciuki_tabs *t, unsigned i, const char *url,
		const char *title, const int *scroll_y);
/** Text for the tab strip: the title, else the host of the address, else
 *  \a blank. Truncated at a character boundary to fit \a n bytes. */
void ciuki_tab_label(const struct ciuki_tab *tab, const char *blank,
		char *out, size_t n);
#endif
