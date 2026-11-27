/* fx-browser2-js: the localStorage files of js_storage.c. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "sdk/netsurf/port/js_storage.h"

static char choices[512];
const char *ciuki_chrome_choices(void) { return choices; }

static void expect(const char *origin, const char *want)
{
	size_t n = 0;
	char *text = ciuki_js_storage_load(origin, &n);
	assert(text != NULL && n == strlen(want) && !strcmp(text, want));
	free(text);
}

struct seen { char log[1024]; };
static int collect(void *context, const char *key, size_t key_length, const char *value, size_t value_length)
{
	struct seen *s = context;
	size_t used = strlen(s->log);
	assert(used + key_length + value_length + 8 < sizeof(s->log));
	snprintf(s->log + used, sizeof(s->log) - used, "[%.*s=%.*s]", (int) key_length, key, (int) value_length, value);
	return 0;
}
static int stop_at_first(void *context, const char *key, size_t key_length, const char *value, size_t value_length)
{
	(void) context; (void) key; (void) key_length; (void) value; (void) value_length;
	return 1;
}

int main(int argc, char **argv)
{
	struct ciuki_js_storage_writer *w;
	size_t n;
	double stamp;

	assert(argc == 2);
	snprintf(choices, sizeof(choices), "%s/Choices", argv[1]);
	assert(ciuki_js_storage_load("http://a.example", &n) == NULL && ciuki_js_storage_size("http://a.example") == 0);
	assert(ciuki_js_storage_stamp("http://a.example") == 0);
	/* whole-text save, per origin, replaced by the next save */
	assert(ciuki_js_storage_save("http://a.example", "{\"k\":\"v\"}", 9) == 0);
	assert(ciuki_js_storage_save("http://b.example:8080", "{\"b\":\"1\"}", 9) == 0);
	expect("http://a.example", "{\"k\":\"v\"}");
	expect("http://b.example:8080", "{\"b\":\"1\"}");
	assert(ciuki_js_storage_size("http://a.example") == strlen("http://a.example\n") + 9);	/* the file: origin line and text */
	stamp = ciuki_js_storage_stamp("http://a.example");
	assert(stamp != 0);
	assert(ciuki_js_storage_save("http://a.example", "{\"k\":\"w\"}", 9) == 0);	/* same size, same second: the save counter differs */
	assert(ciuki_js_storage_stamp("http://a.example") != stamp);
	/* streaming save: JSON escaping of quote, backslash, controls and UTF-8 passes through */
	w = ciuki_js_storage_begin("http://a.example");
	assert(w != NULL);
	assert(ciuki_js_storage_put(w, "q\"k", 3, "a\\b\n\x01\xc3\xa9", 7) == 0);
	assert(ciuki_js_storage_put(w, "e", 1, "", 0) == 0);
	assert(ciuki_js_storage_end(w, true) == 0);
	expect("http://a.example", "{\"q\\\"k\":\"a\\\\b\\u000a\\u0001\xc3\xa9\",\"e\":\"\"}");
	/* the streaming reader gives back what the writer wrote (escapes decoded) */
	{
		struct seen seen = { "" };
		assert(ciuki_js_storage_each("http://a.example", collect, &seen) == 0);
		assert(!strcmp(seen.log, "[q\"k=a\\b\n\x01\xc3\xa9][e=]"));
		assert(ciuki_js_storage_each("http://a.example", stop_at_first, NULL) == -2);
		assert(ciuki_js_storage_each("http://none.example", collect, &seen) == -1);
		/* hand-written text with every escape, a surrogate pair, blanks and an empty object */
		{
			const char *hand = " { \"a\\/b\" : \"\\u00e9\\ud83d\\ude00\\t\\u0041\" , \"z\":\"\" } ";
			assert(ciuki_js_storage_save("http://d.example", hand, strlen(hand)) == 0);
		}
		seen.log[0] = 0;
		assert(ciuki_js_storage_each("http://d.example", collect, &seen) == 0);
		assert(!strcmp(seen.log, "[a/b=\xc3\xa9\xf0\x9f\x98\x80\tA][z=]"));
		assert(ciuki_js_storage_save("http://d.example", "{}", 2) == 0);
		assert(ciuki_js_storage_each("http://d.example", collect, &seen) == 0);
		assert(ciuki_js_storage_save("http://d.example", "{\"a\":1}", 7) == 0);	/* not a string value: invalid */
		assert(ciuki_js_storage_each("http://d.example", collect, &seen) == -1);
		assert(ciuki_js_storage_save("http://d.example", "{\"a\":\"b\"", 9) == 0);	/* truncated */
		assert(ciuki_js_storage_each("http://d.example", collect, &seen) == -1);
	}
	/* an aborted stream leaves the stored file alone and no temporary file */
	w = ciuki_js_storage_begin("http://a.example");
	assert(w != NULL && ciuki_js_storage_put(w, "x", 1, "y", 1) == 0);
	assert(ciuki_js_storage_end(w, false) != 0);
	expect("http://a.example", "{\"q\\\"k\":\"a\\\\b\\u000a\\u0001\xc3\xa9\",\"e\":\"\"}");
	/* bounds: refused origin text, oversized text */
	assert(ciuki_js_storage_save("bad\norigin", "{}", 2) != 0);
	assert(ciuki_js_storage_save("", "{}", 2) != 0);
	{
		char *big = malloc(CIUKI_JS_STORAGE_FILE_MAX + 1);
		assert(big);
		memset(big, 'x', CIUKI_JS_STORAGE_FILE_MAX + 1);
		assert(ciuki_js_storage_save("http://a.example", big, CIUKI_JS_STORAGE_FILE_MAX + 1) != 0);
		free(big);
	}
	expect("http://a.example", "{\"q\\\"k\":\"a\\\\b\\u000a\\u0001\xc3\xa9\",\"e\":\"\"}");
	/* the read-only system fallback has no profile: nothing is stored */
	snprintf(choices, sizeof(choices), "/system/netsurf/Choices");
	assert(ciuki_js_storage_save("http://c.example", "{}", 2) != 0 && ciuki_js_storage_load("http://c.example", &n) == NULL);
	printf("PASS js_storage: per-origin files, streaming save with escaping, abort, bounds, no profile\n");
	return 0;
}
