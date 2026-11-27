/* SPDX-License-Identifier: GPL-2.0-only
 * fx-browser2-js: persistent localStorage files. See js_storage.h. */
#include "js_storage.h"
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#define PROBES 16u

static unsigned generation;	/* bumped by every save of this process: two writes within one mtime tick differ */
#define ORIGIN_MAX 200u

/* chrome.c: "<profile>/Choices" (or the read-only system fallback). Weak so that host test programs that
 * link this file without the front end simply have no profile. */
extern const char *ciuki_chrome_choices(void) __attribute__((weak));

static bool profile_dir(char *out, size_t size)
{
	const char *choices;
	size_t n;

	if (!ciuki_chrome_choices)
		return false;
	choices = ciuki_chrome_choices();
	if (!choices || (n = strlen(choices)) < 9 || strcmp(choices + n - 8, "/Choices") || n - 8 + 14 >= size)
		return false;
	if (!strncmp(choices, "/system/", 8))	/* the read-only fallback: no profile */
		return false;
	memcpy(out, choices, n - 8);
	strcpy(out + n - 8, "/LocalStorage");
	return true;
}

static uint32_t hash(const char *s)
{
	uint32_t h = 2166136261u;
	for (; *s; s++)
		h = (h ^ (unsigned char) *s) * 16777619u;
	return h;
}

static bool path_of(const char *dir, const char *origin, unsigned probe, const char *tail, char *out, size_t size)
{
	/* tail "": the item file; otherwise the 8.3 safe temporary name (extension TMP) */
	int n = *tail ? snprintf(out, size, "%s/%08x.tmp", dir, (unsigned) hash(origin))
		      : snprintf(out, size, "%s/%08x.%03x", dir, (unsigned) hash(origin), probe);
	return n > 0 && (size_t) n < size;
}

static bool origin_ok(const char *origin)
{
	size_t n = origin ? strlen(origin) : 0;
	return n > 0 && n < ORIGIN_MAX && !strpbrk(origin, "\r\n");
}

/* Open the file of `origin`: *probe is the probe whose first line is the origin (found), else the first
 * missing one (not found), or PROBES when all are taken by other origins. */
static FILE *find(const char *dir, const char *origin, unsigned *probe, char *path, size_t size)
{
	char line[ORIGIN_MAX + 2];
	size_t on = strlen(origin);

	for (*probe = 0; *probe < PROBES; (*probe)++) {
		FILE *f;
		if (!path_of(dir, origin, *probe, "", path, size))
			return NULL;
		f = fopen(path, "rb");
		if (!f)
			return NULL;	/* a gap ends the chain: the origin is not stored */
		if (fgets(line, sizeof(line), f) && strlen(line) == on + 1 && !strncmp(line, origin, on) && line[on] == '\n')
			return f;
		fclose(f);
	}
	return NULL;
}

char *ciuki_js_storage_load(const char *origin, size_t *length)
{
	char dir[300], path[340];
	unsigned probe;
	FILE *f;
	long start, end;
	char *text;

	*length = 0;
	if (!origin_ok(origin) || !profile_dir(dir, sizeof(dir)))
		return NULL;
	f = find(dir, origin, &probe, path, sizeof(path));
	if (!f)
		return NULL;
	start = ftell(f);
	if (start < 0 || fseek(f, 0, SEEK_END) || (end = ftell(f)) < start || (size_t) (end - start) > CIUKI_JS_STORAGE_FILE_MAX ||
			fseek(f, start, SEEK_SET)) {
		fclose(f);
		return NULL;
	}
	text = malloc((size_t) (end - start) + 1);
	if (text && fread(text, 1, (size_t) (end - start), f) == (size_t) (end - start)) {
		text[end - start] = 0;
		*length = (size_t) (end - start);
	} else {
		free(text);
		text = NULL;
	}
	fclose(f);
	return text;
}

/* Prepare the files of a save: the item file path and the temporary path; the origin line is written to `f`. */
struct ciuki_js_storage_writer {
	FILE *f;
	char path[340], tmp[348];
	size_t bytes;
	bool first, failed;
};

static struct ciuki_js_storage_writer *writer_open(const char *origin)
{
	char dir[300], line[ORIGIN_MAX + 2], scratch[340];
	unsigned probe;
	FILE *f;
	size_t on;
	struct ciuki_js_storage_writer *w;

	if (!origin_ok(origin) || !profile_dir(dir, sizeof(dir)))
		return NULL;
	(void) mkdir(dir, 0700);
	f = find(dir, origin, &probe, scratch, sizeof(scratch));
	if (f)
		fclose(f);
	if (probe >= PROBES)
		return NULL;
	w = calloc(1, sizeof(*w));
	if (!w)
		return NULL;
	if (!path_of(dir, origin, probe, "", w->path, sizeof(w->path)) || !path_of(dir, origin, probe, "t", w->tmp, sizeof(w->tmp))) {
		free(w);
		return NULL;
	}
	on = strlen(origin);
	snprintf(line, sizeof(line), "%s\n", origin);
	w->f = fopen(w->tmp, "wb");
	if (!w->f || fwrite(line, 1, on + 1, w->f) != on + 1) {
		if (w->f)
			fclose(w->f);
		(void) remove(w->tmp);
		free(w);
		return NULL;
	}
	w->bytes = on + 1;
	return w;
}

static int writer_close(struct ciuki_js_storage_writer *w, bool commit)
{
	int err = (commit && !w->failed) ? 0 : -1;

	if (fflush(w->f) != 0)
		err = -1;
	if (fclose(w->f) != 0)
		err = -1;
	if (err == 0) {
		(void) remove(w->path);	/* rename() onto an existing file is not portable to FAT */
		if (rename(w->tmp, w->path) != 0)
			err = -1;
		else
			generation++;
	}
	if (err != 0)
		(void) remove(w->tmp);
	free(w);
	return err;
}

int ciuki_js_storage_save(const char *origin, const char *json, size_t length)
{
	struct ciuki_js_storage_writer *w;

	if (length > CIUKI_JS_STORAGE_FILE_MAX || !(w = writer_open(origin)))
		return -1;
	if (fwrite(json, 1, length, w->f) != length)
		w->failed = true;
	return writer_close(w, true);
}

struct ciuki_js_storage_writer *ciuki_js_storage_begin(const char *origin)
{
	struct ciuki_js_storage_writer *w = writer_open(origin);

	if (w) {
		w->first = true;
		if (fputc('{', w->f) == EOF)
			w->failed = true;
		w->bytes++;
	}
	return w;
}

/* JSON string of `n` UTF-8 bytes: quote, backslash and control characters escaped. */
static void put_json_string(struct ciuki_js_storage_writer *w, const char *s, size_t n)
{
	static const char hex[] = "0123456789abcdef";
	size_t i, run = 0;

	if (fputc('"', w->f) == EOF)
		w->failed = true;
	w->bytes++;
	for (i = 0; i <= n; i++) {
		unsigned char c = i < n ? (unsigned char) s[i] : 0;
		if (i < n && c >= 0x20 && c != '"' && c != '\\' && c != 0x7f) {
			run++;
			continue;
		}
		if (run && fwrite(s + i - run, 1, run, w->f) != run)
			w->failed = true;
		w->bytes += run;
		run = 0;
		if (i == n)
			break;
		if (c == '"' || c == '\\') {
			if (fputc('\\', w->f) == EOF || fputc(c, w->f) == EOF)
				w->failed = true;
			w->bytes += 2;
		} else {
			char esc[7] = { '\\', 'u', '0', '0', hex[c >> 4], hex[c & 15], 0 };
			if (fputs(esc, w->f) == EOF)
				w->failed = true;
			w->bytes += 6;
		}
	}
	if (fputc('"', w->f) == EOF)
		w->failed = true;
	w->bytes++;
}

int ciuki_js_storage_put(struct ciuki_js_storage_writer *w, const char *key, size_t key_length, const char *value, size_t value_length)
{
	if (!w || w->failed)
		return -1;
	if (!w->first && fputc(',', w->f) == EOF)
		w->failed = true;
	w->first = false;
	put_json_string(w, key, key_length);
	if (fputc(':', w->f) == EOF)
		w->failed = true;
	put_json_string(w, value, value_length);
	w->bytes += 2;
	if (w->bytes > CIUKI_JS_STORAGE_FILE_MAX)
		w->failed = true;
	return w->failed ? -1 : 0;
}

int ciuki_js_storage_end(struct ciuki_js_storage_writer *w, bool commit)
{
	if (!w)
		return -1;
	if (fputc('}', w->f) == EOF)
		w->failed = true;
	return writer_close(w, commit);
}

double ciuki_js_storage_stamp(const char *origin)
{
	char dir[300], path[340];
	unsigned probe;
	FILE *f;
	struct stat st;
	double stamp = 0;

	if (!origin_ok(origin) || !profile_dir(dir, sizeof(dir)))
		return 0;
	f = find(dir, origin, &probe, path, sizeof(path));
	if (!f)
		return 0;
	fclose(f);
	if (!stat(path, &st))
		stamp = (double) st.st_mtime * 1048576.0 + (double) (((unsigned long) st.st_size * 31u + generation) & 0xFFFFFu) + 1.0;
	return stamp;
}

size_t ciuki_js_storage_size(const char *origin)
{
	char dir[300], path[340];
	unsigned probe;
	FILE *f;
	struct stat st;

	if (!origin_ok(origin) || !profile_dir(dir, sizeof(dir)))
		return 0;
	f = find(dir, origin, &probe, path, sizeof(path));
	if (!f)
		return 0;
	fclose(f);
	return !stat(path, &st) && st.st_size > 0 ? (size_t) st.st_size : 0;
}

/* ---- streaming load: the file's JSON object of strings is parsed here, one item at a time ------------------------
 * Only the shape this file writes is accepted: {"key":"value",...} with the JSON string escapes. */
struct sbuf { char *p; size_t n, cap; };

static bool sb_add(struct sbuf *b, const char *s, size_t n)
{
	if (b->n + n + 1 > b->cap) {
		size_t want = b->cap ? b->cap * 2 : 256;
		char *g;
		while (want < b->n + n + 1)
			want *= 2;
		if (want > CIUKI_JS_STORAGE_FILE_MAX + 8)
			return false;
		g = realloc(b->p, want);
		if (!g)
			return false;
		b->p = g;
		b->cap = want;
	}
	memcpy(b->p + b->n, s, n);
	b->n += n;
	b->p[b->n] = 0;
	return true;
}

static size_t utf8_put(unsigned long cp, char *out)
{
	if (cp < 0x80) { out[0] = (char) cp; return 1; }
	if (cp < 0x800) { out[0] = (char) (0xc0 | (cp >> 6)); out[1] = (char) (0x80 | (cp & 63)); return 2; }
	if (cp < 0x10000) {
		out[0] = (char) (0xe0 | (cp >> 12)); out[1] = (char) (0x80 | ((cp >> 6) & 63)); out[2] = (char) (0x80 | (cp & 63));
		return 3;
	}
	out[0] = (char) (0xf0 | (cp >> 18)); out[1] = (char) (0x80 | ((cp >> 12) & 63));
	out[2] = (char) (0x80 | ((cp >> 6) & 63)); out[3] = (char) (0x80 | (cp & 63));
	return 4;
}

static int hex4(FILE *f, unsigned long *out)
{
	unsigned long v = 0;
	for (int i = 0; i < 4; i++) {
		int c = fgetc(f);
		if (c >= '0' && c <= '9') c -= '0';
		else if (c >= 'a' && c <= 'f') c = c - 'a' + 10;
		else if (c >= 'A' && c <= 'F') c = c - 'A' + 10;
		else return -1;
		v = v * 16 + (unsigned) c;
	}
	*out = v;
	return 0;
}

/* The opening quote is consumed; the closing one is consumed too. */
static int read_string(FILE *f, struct sbuf *b)
{
	int c;

	b->n = 0;
	if (!sb_add(b, "", 0))
		return -1;
	while ((c = fgetc(f)) != EOF && c != '"') {
		char one[4];
		if (c != '\\') {
			one[0] = (char) c;
			if (!sb_add(b, one, 1))
				return -1;
			continue;
		}
		c = fgetc(f);
		switch (c) {
		case '"': case '\\': case '/': one[0] = (char) c; break;
		case 'b': one[0] = '\b'; break;
		case 'f': one[0] = '\f'; break;
		case 'n': one[0] = '\n'; break;
		case 'r': one[0] = '\r'; break;
		case 't': one[0] = '\t'; break;
		case 'u': {
			unsigned long cp, lo;
			char enc[4];
			size_t n;
			if (hex4(f, &cp))
				return -1;
			if (cp >= 0xd800 && cp < 0xdc00) {	/* a high surrogate pairs with a following \uDC00..DFFF */
				int a = fgetc(f), u = a == '\\' ? fgetc(f) : 0;
				if (a == '\\' && u == 'u' && !hex4(f, &lo) && lo >= 0xdc00 && lo < 0xe000)
					cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
				else
					return -1;
			}
			n = utf8_put(cp, enc);
			if (!sb_add(b, enc, n))
				return -1;
			continue;
		}
		default: return -1;
		}
		if (!sb_add(b, one, 1))
			return -1;
	}
	return c == '"' ? 0 : -1;
}

static int skip_blank(FILE *f)
{
	int c;
	do c = fgetc(f); while (c == ' ' || c == '\t' || c == '\r' || c == '\n');
	return c;
}

int ciuki_js_storage_each(const char *origin, int (*item)(void *context, const char *key, size_t key_length,
		const char *value, size_t value_length), void *context)
{
	char dir[300], path[340];
	unsigned probe;
	FILE *f;
	struct sbuf key = { 0 }, value = { 0 };
	int c, result = -1;

	if (!origin_ok(origin) || !profile_dir(dir, sizeof(dir)))
		return -1;
	f = find(dir, origin, &probe, path, sizeof(path));	/* positioned after the origin line */
	if (!f)
		return -1;
	if (skip_blank(f) != '{')
		goto out;
	c = skip_blank(f);
	if (c == '}') {
		result = 0;
		goto out;
	}
	for (;;) {
		if (c != '"' || read_string(f, &key) || skip_blank(f) != ':' || skip_blank(f) != '"' || read_string(f, &value)) /* l10n-ignore: JSON syntax */
			goto out;
		if (item(context, key.p, key.n, value.p, value.n) != 0) {
			result = -2;
			goto out;
		}
		c = skip_blank(f);
		if (c == '}') {
			result = 0;
			goto out;
		}
		if (c != ',')
			goto out;
		c = skip_blank(f);
	}
out:
	free(key.p);
	free(value.p);
	fclose(f);
	return result;
}
