/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: address bar suggestions.
 *
 * Candidates are the bookmarks and the visited pages. A candidate matches
 * when every word typed occurs in its address or its title (case-folded
 * ASCII); it ranks by where the first word matches (address start after the
 * scheme and "www.", then a word start, then anywhere), bookmarks before
 * visited pages, then by visit count and recency. Pure data, bounded. */
#ifndef CIUKI_NETSURF_SUGGEST_H
#define CIUKI_NETSURF_SUGGEST_H
#include <stddef.h>
#include <stdint.h>

#define CIUKI_SUGGEST_MAX 8
#define CIUKI_SUGGEST_URL 256
#define CIUKI_SUGGEST_TITLE 96

struct ciuki_suggest_entry {
	char url[CIUKI_SUGGEST_URL];
	char title[CIUKI_SUGGEST_TITLE];
	unsigned visits;
	uint64_t last_visit;		/* seconds, larger is newer */
	int bookmark;
};

struct ciuki_suggestion {
	char url[CIUKI_SUGGEST_URL];
	char title[CIUKI_SUGGEST_TITLE];
	int bookmark;
	int score;
};

/** The best matches for \a query in rank order (at most \a max,
 *  CIUKI_SUGGEST_MAX at most). An empty query gives none. */
unsigned ciuki_suggest(const struct ciuki_suggest_entry *entries, unsigned count,
		const char *query, struct ciuki_suggestion *out, unsigned max);

/** Whether every word of \a query (at most four, case-folded ASCII) occurs in
 *  \a first or \a second (either may be NULL). An empty query matches. The
 *  address bar and the Library search share this rule. */
int ciuki_text_matches(const char *query, const char *first, const char *second);

/** The row text: the title and the address, or the address alone. */
void ciuki_suggestion_label(const struct ciuki_suggestion *s, char *out, size_t n);
#endif
