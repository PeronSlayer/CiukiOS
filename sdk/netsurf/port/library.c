/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: see library.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "library.h"
#include "suggest.h"
#include "l10n.h"

static void copy(char *dst, size_t n, const char *src)
{
	size_t len = src ? strlen(src) : 0;
	if (len >= n) {
		len = n - 1;
		while (len > 0 && ((unsigned char) src[len] & 0xc0) == 0x80)	/* never cut a UTF-8 sequence */
			len--;
	}
	if (len)
		memcpy(dst, src, len);
	dst[len] = 0;
}

void ciuki_library_reset(struct ciuki_library *lib, enum ciuki_library_page page, const char *query)
{
	lib->page = page < CIUKI_LIB_PAGES ? page : CIUKI_LIB_BOOKMARKS;
	copy(lib->query, sizeof(lib->query), query);
	lib->count = lib->skipped = 0;
}

struct ciuki_library *ciuki_library_new(enum ciuki_library_page page, const char *query)
{
	struct ciuki_library *lib = calloc(1, sizeof(*lib));
	if (lib)
		ciuki_library_reset(lib, page, query);
	return lib;
}

int ciuki_library_add(struct ciuki_library *lib, const char *url, const char *title,
		uint64_t when, uint64_t bytes, int state)
{
	struct ciuki_library_row *r;

	/* a bookmark or visited page needs an address; a download that did not
	 * finish has only a name */
	if (!url)
		url = "";
	if (lib->page == CIUKI_LIB_DOWNLOADS ? !url[0] && !(title && title[0]) : !url[0])
		return 0;
	if (!ciuki_text_matches(lib->query, url, title))
		return 0;
	if (lib->count >= CIUKI_LIBRARY_MAX) {
		lib->skipped++;
		return -1;
	}
	r = &lib->row[lib->count++];
	memset(r, 0, sizeof(*r));
	copy(r->url, sizeof(r->url), url);
	copy(r->title, sizeof(r->title), title);
	r->when = when;
	r->bytes = bytes;
	r->state = state;
	r->key = -1;
	r->parent = -1;
	return 1;
}

int ciuki_library_add_node(struct ciuki_library *lib, const char *url, const char *title,
		int node, int parent, unsigned depth, int folder)
{
	struct ciuki_library_row *r;
	int searching = lib->query[0] != 0;

	if (!url)
		url = "";
	if (!folder && !url[0])
		return 0;
	if (searching && !ciuki_text_matches(lib->query, url, title))
		return 0;
	if (lib->count >= CIUKI_LIBRARY_MAX) {
		lib->skipped++;
		return -1;
	}
	r = &lib->row[lib->count++];
	memset(r, 0, sizeof(*r));
	copy(r->url, sizeof(r->url), url);
	copy(r->title, sizeof(r->title), title);
	r->key = node;
	r->parent = parent;
	r->depth = searching ? 0 : (unsigned char) (depth > 8 ? 8 : depth);
	r->folder = folder != 0;
	return 1;
}

int ciuki_library_add_live(struct ciuki_library *lib, const char *name, uint64_t bytes,
		uint64_t total, int state, int slot)
{
	struct ciuki_library_row *r;

	if (!ciuki_text_matches(lib->query, "", name))
		return 0;
	if (lib->count >= CIUKI_LIBRARY_MAX) {
		lib->skipped++;
		return -1;
	}
	r = &lib->row[lib->count++];
	memset(r, 0, sizeof(*r));
	copy(r->title, sizeof(r->title), name);
	r->bytes = bytes;
	r->total = total;
	r->state = state;
	r->key = slot;
	r->parent = -1;
	return 1;
}

/* days since 1970-01-01 of a time in the zone */
static int64_t day_of(uint64_t t, int tz)
{
	int64_t local = (int64_t) t + tz;
	return local >= 0 ? local / 86400 : -((-local + 86399) / 86400);
}

/* civil date from a day number (Howard Hinnant's days_from_civil, inverted) */
static void civil(int64_t days, int *y, int *m, int *d)
{
	int64_t z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
	unsigned doe = (unsigned) (z - era * 146097);
	unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	int64_t yy = (int64_t) yoe + era * 400;
	unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;

	*d = (int) (doy - (153 * mp + 2) / 5 + 1);
	*m = (int) (mp < 10 ? mp + 3 : mp - 9);
	*y = (int) (yy + (*m <= 2));
}

void ciuki_library_when(uint64_t now, uint64_t when, int tz, char *out, size_t n)
{
	int64_t today = day_of(now, tz), day = day_of(when, tz);
	int y, m, d;

	if (!n)
		return;
	out[0] = 0;
	if (!when)
		return;
	if (day == today || day == today - 1) {
		unsigned seconds = (unsigned) (((int64_t) when + tz) - day * 86400);
		snprintf(out, n, "%s %02u:%02u", day == today ? _("Today") : _("Yesterday"),
				seconds / 3600 % 24, seconds / 60 % 60);
		return;
	}
	civil(day, &y, &m, &d);
	snprintf(out, n, "%04d-%02d-%02d", y, m, d);
}

void ciuki_library_size(uint64_t bytes, char *out, size_t n)
{
	static const char *const unit[] = { "KB", "MB", "GB" };
	uint64_t scaled = bytes;
	unsigned u = 0;

	if (bytes < 1024) {
		snprintf(out, n, "%u B", (unsigned) bytes);
		return;
	}
	/* tenths, rounded down: 1536 bytes is 1.5 KB */
	for (u = 0, scaled = bytes * 10 / 1024; scaled >= 10240 && u < 2; u++)
		scaled /= 1024;
	snprintf(out, n, "%u.%u %s", (unsigned) (scaled / 10), (unsigned) (scaled % 10), unit[u]);
}

int ciuki_download_live(int state)
{
	return state == CIUKI_DL_RUNNING || state == CIUKI_DL_READY || state == CIUKI_DL_FLUSHING;
}

const char *ciuki_download_state_name(int state)
{
	switch (state) {
	case CIUKI_DL_SAVED: return _("Saved");
	case CIUKI_DL_FAILED: return _("Failed");
	case CIUKI_DL_RUNNING: return _("Downloading");
	case CIUKI_DL_READY: return _("Ready to save");
	case CIUKI_DL_FLUSHING: return _("Saving");
	default: return _("Cancelled");
	}
}

void ciuki_library_format(struct ciuki_library *lib, uint64_t now, int tz)
{
	for (unsigned i = 0; i < lib->count; i++) {
		const struct ciuki_library_row *r = &lib->row[i];
		unsigned indent = lib->page == CIUKI_LIB_BOOKMARKS ? r->depth * 2u : 0;
		memset(lib->cell[i], 0, sizeof(lib->cell[i]));
		memset(lib->name[i], ' ', indent);
		snprintf(lib->name[i] + indent, sizeof(lib->name[i]) - indent, "%s", r->title[0] ? r->title : r->url);
		if (lib->page == CIUKI_LIB_HISTORY) {
			ciuki_library_when(now, r->when, tz, lib->cell[i][0], CIUKI_LIBRARY_CELL);
		} else if (lib->page == CIUKI_LIB_DOWNLOADS) {
			if (r->state == CIUKI_DL_RUNNING && r->total) {
				uint64_t percent = r->bytes >= r->total ? 100 : r->bytes * 100 / r->total;
				snprintf(lib->cell[i][0], CIUKI_LIBRARY_CELL, "%s %u%%", ciuki_download_state_name(r->state),
						(unsigned) percent);
			} else {
				snprintf(lib->cell[i][0], CIUKI_LIBRARY_CELL, "%s", ciuki_download_state_name(r->state));
			}
			if (r->state == CIUKI_DL_SAVED || ciuki_download_live(r->state))
				ciuki_library_size(r->bytes, lib->cell[i][1], CIUKI_LIBRARY_CELL);
		}
	}
}

void ciuki_download_log_add(struct ciuki_download_log *log, const char *name, const char *path,
		uint64_t bytes, uint64_t when, int state)
{
	struct ciuki_library_row *r;

	if (log->count == CIUKI_DOWNLOAD_LOG)
		log->count--;			/* the oldest leaves */
	memmove(&log->row[1], &log->row[0], log->count * sizeof(log->row[0]));
	r = &log->row[0];
	memset(r, 0, sizeof(*r));
	copy(r->title, sizeof(r->title), name);
	copy(r->url, sizeof(r->url), path);
	r->when = when;
	r->bytes = bytes;
	r->state = state;
	r->key = -1;
	r->parent = -1;
	log->count++;
}

void ciuki_download_log_remove(struct ciuki_download_log *log, unsigned index)
{
	if (index >= log->count)
		return;
	memmove(&log->row[index], &log->row[index + 1], (log->count - index - 1) * sizeof(log->row[0]));
	log->count--;
}

void ciuki_download_log_clear(struct ciuki_download_log *log)
{
	log->count = 0;
}

void ciuki_library_folder(const char *path, char *out, size_t n)
{
	const char *slash = path ? strrchr(path, '/') : NULL;
	size_t len = slash && slash > path ? (size_t) (slash - path) : 0;

	if (!n)
		return;
	if (!len) {
		copy(out, n, "/");
		return;
	}
	if (len >= n)
		len = n - 1;
	memcpy(out, path, len);
	out[len] = 0;
}

/* ---- the profile file Downloads.lst ------------------------------------------
 * "CiukiDownloads 1", then one line per entry, newest first:
 * state TAB time TAB bytes TAB name TAB path. Tabs and control characters of a
 * name or path are written as spaces, so a line always parses back. */
#define DOWNLOAD_HEADER "CiukiDownloads 1"	/* l10n: ignore (file format marker) */

static void clean(char *out, size_t n, const char *in)
{
	size_t i = 0;

	for (; in[i] && i + 1 < n; i++)
		out[i] = (unsigned char) in[i] < 0x20 || in[i] == 0x7f ? ' ' : in[i];
	out[i] = 0;
}

int ciuki_download_log_write(const struct ciuki_download_log *log, FILE *out)
{
	if (fprintf(out, "%s\n", DOWNLOAD_HEADER) < 0)
		return -1;
	for (unsigned i = 0; i < log->count; i++) {
		const struct ciuki_library_row *r = &log->row[i];
		char name[CIUKI_LIBRARY_TITLE], path[CIUKI_LIBRARY_URL];

		if (r->state != CIUKI_DL_SAVED && r->state != CIUKI_DL_FAILED && r->state != CIUKI_DL_CANCELLED)
			continue;
		clean(name, sizeof(name), r->title);
		clean(path, sizeof(path), r->url);
		if (fprintf(out, "%d\t%llu\t%llu\t%s\t%s\n", r->state, (unsigned long long) r->when,
				(unsigned long long) r->bytes, name, path) < 0)
			return -1;
	}
	return fflush(out) ? -1 : 0;
}

/* the next tab-separated field of \a *at, ended in place; NULL at the end */
static char *field(char **at)
{
	char *start = *at, *end;

	if (!start)
		return NULL;
	end = strchr(start, '\t');
	if (end) {
		*end = 0;
		*at = end + 1;
	} else
		*at = NULL;
	return start;
}

static int number(const char *text, uint64_t *value)
{
	char *end;
	unsigned long long v;

	if (!text || !*text || *text < '0' || *text > '9')
		return 0;
	v = strtoull(text, &end, 10);
	if (*end || v > 0xffffffffffffull)	/* 2^48: far beyond any size or date */
		return 0;
	*value = v;
	return 1;
}

int ciuki_download_log_read(struct ciuki_download_log *log, FILE *in)
{
	char *line = malloc(CIUKI_DOWNLOAD_LINE + 2);

	log->count = 0;
	if (!line)
		return -1;
	if (!fgets(line, CIUKI_DOWNLOAD_LINE + 2, in) || strcmp(line, DOWNLOAD_HEADER "\n")) {
		free(line);
		return -1;
	}
	while (log->count < CIUKI_DOWNLOAD_LOG && fgets(line, CIUKI_DOWNLOAD_LINE + 2, in)) {
		char *at = line, *state, *when, *bytes, *name, *path;
		uint64_t s, w, b;
		size_t len = strlen(line);

		if (len > CIUKI_DOWNLOAD_LINE || line[len - 1] != '\n')
			break;				/* too long, or cut: nothing after it can be trusted */
		line[len - 1] = 0;
		state = field(&at);
		when = field(&at);
		bytes = field(&at);
		name = field(&at);
		path = at;			/* the rest of the line */
		if (!path || !number(state, &s) || s > CIUKI_DL_CANCELLED || !number(when, &w) || !number(bytes, &b) || !name[0])
			continue;
		if (strchr(path, '\t'))
			continue;
		ciuki_download_log_add(log, name, path, b, w, (int) s);
	}
	/* the lines were added newest-last by ciuki_download_log_add: put the file's order back */
	for (unsigned i = 0; i < log->count / 2; i++) {
		struct ciuki_library_row t = log->row[i];
		log->row[i] = log->row[log->count - 1 - i];
		log->row[log->count - 1 - i] = t;
	}
	if (ferror(in)) {
		free(line);
		return -1;
	}
	free(line);
	return (int) log->count;
}
