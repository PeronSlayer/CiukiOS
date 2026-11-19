/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: see suggest.h. */
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "suggest.h"

static int fold(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* position of the case-folded \a word in \a text, or -1 */
static int find(const char *text, const char *word)
{
	size_t wl = strlen(word), tl = strlen(text);
	if (!wl)
		return 0;
	for (size_t i = 0; i + wl <= tl; i++) {
		size_t k = 0;
		while (k < wl && fold((unsigned char) text[i + k]) == fold((unsigned char) word[k]))
			k++;
		if (k == wl)
			return (int) i;
	}
	return -1;
}

static int word_start(const char *text, int at)
{
	return at == 0 || !isalnum((unsigned char) text[at - 1]);
}

/* the address without "scheme://" and "www." */
static const char *bare(const char *url)
{
	const char *p = strstr(url, "://");
	p = p ? p + 3 : url;
	if (fold(p[0]) == 'w' && fold(p[1]) == 'w' && fold(p[2]) == 'w' && p[3] == '.')
		p += 4;
	return p;
}

static int score(const struct ciuki_suggest_entry *e, char words[][64], unsigned nwords)
{
	const char *b = bare(e->url);
	int total = 0;
	for (unsigned i = 0; i < nwords; i++) {
		int in_url = find(e->url, words[i]), in_title = find(e->title, words[i]);
		int s;
		if (in_url < 0 && in_title < 0)
			return -1;
		if (in_url >= 0 && find(b, words[i]) == 0)
			s = 1000;
		else if (in_url >= 0 && word_start(e->url, in_url))
			s = 700;
		else if (in_title >= 0 && word_start(e->title, in_title))
			s = 500;
		else
			s = 200;
		total += i == 0 ? s : s / 4;
	}
	total += e->bookmark ? 100 : 0;
	total += e->visits > 50 ? 50 : (int) e->visits;
	return total;
}

static unsigned split_words(const char *query, char words[][64])
{
	unsigned nwords = 0;
	const char *p = query;

	while (p && *p && nwords < 4) {
		size_t len;
		while (*p == ' ')
			p++;
		len = strcspn(p, " ");
		if (!len)
			break;
		if (len >= sizeof(words[0]))
			len = sizeof(words[0]) - 1;
		memcpy(words[nwords], p, len);
		words[nwords][len] = 0;
		nwords++;
		p += strcspn(p, " ");
	}
	return nwords;
}

int ciuki_text_matches(const char *query, const char *first, const char *second)
{
	char words[4][64];
	unsigned nwords = split_words(query, words);

	for (unsigned i = 0; i < nwords; i++)
		if ((!first || find(first, words[i]) < 0) && (!second || find(second, words[i]) < 0))
			return 0;
	return 1;
}

unsigned ciuki_suggest(const struct ciuki_suggest_entry *entries, unsigned count,
		const char *query, struct ciuki_suggestion *out, unsigned max)
{
	char words[4][64];
	unsigned nwords = split_words(query, words), n = 0;

	if (max > CIUKI_SUGGEST_MAX)
		max = CIUKI_SUGGEST_MAX;
	if (!nwords || !max)
		return 0;
	for (unsigned i = 0; i < count; i++) {
		struct ciuki_suggestion s;
		int sc = score(&entries[i], words, nwords);
		unsigned at;
		if (sc < 0)
			continue;
		/* the same address once (a bookmark wins) */
		for (at = 0; at < n; at++) {
			if (!strcmp(out[at].url, entries[i].url))
				break;
		}
		memset(&s, 0, sizeof(s));
		snprintf(s.url, sizeof(s.url), "%s", entries[i].url);
		snprintf(s.title, sizeof(s.title), "%s", entries[i].title);
		s.bookmark = entries[i].bookmark;
		/* newer pages rank slightly higher at equal score */
		s.score = sc * 4 + (int) (entries[i].last_visit >> 20 & 3);
		if (at < n) {
			if (s.score <= out[at].score)
				continue;
			memmove(&out[at], &out[at + 1], (n - at - 1) * sizeof(out[0]));
			n--;
		}
		/* insert in rank order */
		at = n;
		while (at > 0 && out[at - 1].score < s.score)
			at--;
		if (at >= max)
			continue;
		if (n == max)
			n--;
		memmove(&out[at + 1], &out[at], (n - at) * sizeof(out[0]));
		out[at] = s;
		n++;
	}
	return n;
}

void ciuki_suggestion_label(const struct ciuki_suggestion *s, char *out, size_t n)
{
	if (s->title[0])
		snprintf(out, n, "%s - %s", s->title, s->url);
	else
		snprintf(out, n, "%s", s->url);
}
