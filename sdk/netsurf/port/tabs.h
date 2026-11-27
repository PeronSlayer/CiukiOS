/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: the tab list of the browser window.
 *
 * A tab is a browser window of its own (the front end's gui window; \a handle
 * is the core's browser_window), so it keeps its page, form fields, history
 * and script state while another tab is shown. This list keeps what the strip
 * and the address box need: the address, the title, whether the tab is
 * loading, and the opaque handles the chrome owns. Pure data, no allocation. */
#ifndef CIUKI_NETSURF_TABS_H
#define CIUKI_NETSURF_TABS_H
#include <stddef.h>
#include <stdint.h>
struct nsurl;

#define CIUKI_TABS_MAX 8
#define CIUKI_TAB_URL 512
#define CIUKI_TAB_TITLE 64
#define CIUKI_TAB_NAME 128	/* window_names.h CIUKI_WINDOW_NAME */
#define CIUKI_TAB_ICON 16	/* the page icon of a tab: 16x16 pixels */
#define CIUKI_TAB_ID 17		/* 16 hex digits and NUL (window_names.h) */

struct ciuki_tab {
	char url[CIUKI_TAB_URL];
	char title[CIUKI_TAB_TITLE];
	int scroll_y;			/* kept for callers that save a position; the window keeps its own */
	void *handle;			/* the tab's browser window (the chrome's), NULL until it exists */
	struct nsurl *shown;		/* the address the core last displayed (a reference the chrome owns) */
	int loading;			/* the tab's page is loading */
	/* fx-browser2-ui round 3 */
	char id[CIUKI_TAB_ID];		/* the tab's window handle for window.open() proxies (16 hex digits), "" when none */
	unsigned char script;		/* opened by window.open(): a script may close it */
	unsigned char unloaded;		/* the page was dropped to save memory; it is loaded again when the tab is shown */
	unsigned char focus_address;	/* the address box had the focus when the tab was left */
	unsigned long shown_at;		/* sequence number of the last time the tab was shown (0: never), for the oldest-first order */
	size_t bytes;			/* the page's memory as last estimated */
	unsigned char restore_scroll;	/* a page loaded again goes back to scroll_y once its layout reaches that far */
	uint64_t restore_by_ms;		/* ... or at the latest at this time (monotonic ms), whatever its height */
	char owner[CIUKI_TAB_ID];	/* the tab (its id) this one was opened from; closing returns to it */
	char name[CIUKI_TAB_NAME];	/* the window name kept while the tab is unloaded (target="name") */
	/* fx-browser2-ui round 5 */
	unsigned char has_icon;		/* the page's icon (favicon) is in \a icon */
	uint32_t icon[CIUKI_TAB_ICON * CIUKI_TAB_ICON];	/* 16x16 ARGB, not premultiplied; kept while the tab is unloaded (shown dimmed) */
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
/** Keep \a rgba (width \a w, height \a h, rows \a stride bytes apart; bytes R, G, B, A as the framebuffer bitmaps hold them,
 *  alpha taken as 255 when \a opaque) as the icon of tab \a t, reduced to 16x16 by averaging the source pixels each icon pixel
 *  covers (weighted by alpha, so a transparent edge does not darken the colour). Returns 0, or -1 for a bitmap that is empty
 *  or over 1024 pixels on a side (the tab is left without an icon). */
int ciuki_tab_icon_set(struct ciuki_tab *t, const uint8_t *rgba, int w, int h, size_t stride, int opaque);
/** The tab has no icon. */
void ciuki_tab_icon_clear(struct ciuki_tab *t);
/** Text for the tab strip: the title, else the host of the address, else
 *  \a blank. Truncated at a character boundary to fit \a n bytes. */
void ciuki_tab_label(const struct ciuki_tab *tab, const char *blank,
		char *out, size_t n);

/* ---- fx-browser2-ui round 3: the memory of a tab ---------------------------
 * Every tab keeps a whole document, its images and scripts (the document,
 * image and script ledgers admit them as one process), so eight tabs can ask
 * for more than the machine has. A tab not shown gets a budget; one over it,
 * or the oldest one when memory is short, is unloaded: its window is destroyed
 * and only its address, title and scroll offset are kept, and showing it loads
 * the page again (the way a browser discards a background tab). */
#define CIUKI_TAB_BUDGET_MIN (4u * 1024u * 1024u)
#define CIUKI_TAB_BUDGET_MAX (32u * 1024u * 1024u)
/* free memory below this unloads the oldest background tab (one per pass): at a
 * quarter of it the document ledger already admits less than 3 MiB per document */
#define CIUKI_TAB_LOW_FREE (12u * 1024u * 1024u)
/* after a low-memory unload the next waits this long (the browser's freed memory need not return to the system at once) */
#define CIUKI_TAB_LOW_WAIT_MS 5000u
/* a page loaded again has this long after it finished loading to grow tall enough for its old scroll offset */
#define CIUKI_TAB_RESTORE_MS 3000u

/** The memory a page holds, estimated from what the core can tell: the HTML
 *  source (the DOM and the boxes weigh about eight times its size: the ledger's
 *  352 bytes per node over roughly 44 source bytes per node), the other
 *  downloaded objects (style sheets, scripts, fonts: twice their size) and the
 *  decoded images (4 bytes a pixel). Saturates. */
size_t ciuki_tab_bytes(size_t html_source, size_t other_source, uint64_t image_pixels);
/** A tab's budget: an eighth of what the browser could hold in all (the memory free
 *  now plus what \a held bytes the tabs already hold), between 4 and 32 MiB. */
size_t ciuki_tab_budget(size_t free_bytes, size_t held);
/** The tab to unload now, or -1: a background tab that is loaded and finished
 *  loading and whose \a bytes are over \a budget (the largest first); else, when
 *  \a free_bytes is under CIUKI_TAB_LOW_FREE, the background tab shown longest ago.
 *  The tab shown (\a t->active), the ones already unloaded, the ones loading and the
 *  ones without a window are never picked. */
int ciuki_tabs_pick_unload(const struct ciuki_tabs *t, size_t free_bytes, size_t budget);
/** Mark tab \a i unloaded: no window, no estimate, no address of the page shown. */
void ciuki_tabs_unloaded(struct ciuki_tabs *t, unsigned i);
#endif
