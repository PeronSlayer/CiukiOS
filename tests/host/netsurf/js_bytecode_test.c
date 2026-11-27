/* fx-nsresponsive round 3: the QuickJS bytecode cache and the background
 * script compiler (sdk/netsurf/port/js_bytecode.h, duk_qjs.c).
 * Usage: js_bytecode_test [nocache]. Prints "compile miss_ms= hit_ms=" (UI
 * thread CPU time) for the test driver. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "sdk/netsurf/port/duk_qjs.h"
#include "sdk/netsurf/port/js_bytecode.h"

static void *a_alloc(void *u, duk_size_t n) { (void) u; return malloc(n); }
static void *a_realloc(void *u, void *p, duk_size_t n) { (void) u; return realloc(p, n); }
static void a_free(void *u, void *p) { (void) u; free(p); }
duk_bool_t dukky_check_timeout(void *udata) { (void) udata; return 0; }

static double thread_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}
static void stats(struct ciuki_js_cache_stats *s) { ciuki_js_cache_stats_get(s); }
/* js_bytecode.inc (built with -DCIUKI_JS_BYTECODE_TEST): replaces the key hash. */
extern uint64_t (*ciuki_js_test_hash)(const char *src, size_t len);
static uint64_t one_hash(const char *src, size_t len) { (void) src; (void) len; return 42; }

/* A script shaped like a module batch: many small functions and calls.
 * Its value is the sum of f_i(i, 2) = i + seed + 6 over every function. */
static char *script(size_t target, unsigned seed, size_t *len, double *expect)
{
	size_t cap = target + 4096, n = 0;
	char *s = malloc(cap);
	unsigned i = 0;
	double sum = 0;
	assert(s);
	n += (size_t) snprintf(s + n, cap - n, "var R%u = 0;\n", seed);
	while (n + 512 < target) {
		n += (size_t) snprintf(s + n, cap - n,
			"function f%u_%u(a, b) { var o = { k: a + %u, s: 'module %u text', l: [1, 2, 3] };\n"
			"  for (var i = 0; i < 3; i++) { o.k += b * i; }\n  return o.k; }\nR%u += f%u_%u(%u, 2);\n",
			seed, i, seed, i, seed, seed, i, i);
		sum += i + seed + 6;
		i++;
	}
	n += (size_t) snprintf(s + n, cap - n, "R%u;\n", seed);
	*len = n;
	if (expect) *expect = sum;
	return s;
}

/* Compile (timed) and run; returns 0, or -1 on a compile/run error with the
 * message in err. */
static int run(duk_context *c, const char *src, size_t len, const char *name, duk_uint_t flags,
		double *ms, double *value, char *err, size_t errlen)
{
	double t0 = thread_ms();
	duk_push_string(c, name);
	int r = duk_pcompile_lstring_filename(c, flags, src, len);
	if (ms) *ms = thread_ms() - t0;
	if (r == 0) r = duk_pcall(c, 0);
	if (r != 0) {
		const char *m = duk_safe_to_string(c, -1);
		if (err) snprintf(err, errlen, "%s", m ? m : "?");
		duk_pop(c);
		return -1;
	}
	if (value) *value = duk_get_number(c, -1);
	duk_pop(c);
	return 0;
}
static duk_context *heap(void)
{
	duk_context *c = duk_create_heap(a_alloc, a_realloc, a_free, NULL, NULL);
	assert(c);
	return c;
}
static void wait_jobs(void)
{
	for (int i = 0; i < 30000; i++) {
		struct ciuki_js_cache_stats s;
		stats(&s);
		if (s.jobs == s.jobs_ok + s.jobs_failed + s.jobs_abandoned) return;
		struct timespec d = { 0, 1000000 };
		nanosleep(&d, NULL);
	}
	assert(!"background jobs did not finish in 30 s");
}

int main(int argc, char **argv)
{
	bool nocache = argc > 1 && !strcmp(argv[1], "nocache");
	struct ciuki_js_cache_stats s0, s1;
	double expect, v1, v2, miss_ms, hit_ms;
	size_t len;
	char err[256];
	assert(ciuki_js_cache_enabled() == !nocache);

	/* 1. A 600 KB script compiled in one heap is read back in another. */
	char *big = script(600 * 1024, 1, &len, &expect);
	duk_context *h1 = heap(), *h2 = heap();
	stats(&s0);
	assert(run(h1, big, len, "https://example.test/load.php?modules=a", DUK_COMPILE_EVAL, &miss_ms, &v1, err, sizeof(err)) == 0);
	assert(run(h2, big, len, "https://example.test/load.php?modules=a", DUK_COMPILE_EVAL, &hit_ms, &v2, err, sizeof(err)) == 0);
	stats(&s1);
	assert(v1 == expect && v2 == expect);
	printf("compile bytes=%zu miss_ms=%.2f hit_ms=%.2f\n", len, miss_ms, hit_ms);
	if (nocache) {
		assert(s1.hits == 0 && s1.stores == 0);
		assert(ciuki_js_compile_start((const uint8_t *) big, len, "x") == NULL);
		printf("js_bytecode_test nocache: ok\n");
		duk_destroy_heap(h1); duk_destroy_heap(h2); free(big);
		return 0;
	}
	assert(s1.misses == s0.misses + 1 && s1.stores == s0.stores + 1 && s1.hits == s0.hits + 1);
	assert(hit_ms * 2 < miss_ms);

	/* 2. The key: another name, strict mode and another text are misses. */
	stats(&s0);
	assert(run(h2, big, len, "https://example.test/other.js", DUK_COMPILE_EVAL, NULL, &v2, err, sizeof(err)) == 0);
	assert(run(h2, big, len, "https://example.test/load.php?modules=a", DUK_COMPILE_EVAL | DUK_COMPILE_STRICT, NULL, &v2, err, sizeof(err)) == 0);
	big[len - 3] = ' ';	/* "R1;" -> "R ;" is a different text (and an error) */
	assert(run(h2, big, len, "https://example.test/load.php?modules=a", DUK_COMPILE_EVAL, NULL, NULL, err, sizeof(err)) != 0);
	big[len - 3] = '1';
	stats(&s1);
	assert(s1.hits == s0.hits && s1.misses == s0.misses + 3);
	/* 3. A small script is not kept. */
	stats(&s0);
	assert(run(h2, "1 + 2", 5, "small.js", DUK_COMPILE_EVAL, NULL, &v2, err, sizeof(err)) == 0 && v2 == 3);
	stats(&s1);
	assert(s1.stores == s0.stores && s1.misses == s0.misses);

	/* 4. Line numbers and Function.prototype.toString survive the cache. */
	{
		size_t n = 0, cap = 8192;
		char *t = malloc(cap);
		n += (size_t) snprintf(t + n, cap - n, "function keep() { return 42; }\n");
		while (n < 6000) n += (size_t) snprintf(t + n, cap - n, "var pad%zu = %zu;\n", n, n);
		n += (size_t) snprintf(t + n, cap - n, "if (keep.toString().indexOf('return 42') < 0) throw new Error('no source');\n"
			"function thrower() { throw new Error('line'); }\ntry { thrower(); } catch (e) { e.stack; }\n");
		/* the line of "throw new Error('line')" */
		unsigned line = 1;
		for (size_t i = 0; i < n; i++) if (t[i] == '\n') line++;
		line -= 2;
		char want[64];
		snprintf(want, sizeof(want), "lines.js:%u", line);
		for (int pass = 0; pass < 2; pass++) {
			duk_context *h = heap();
			duk_push_string(h, "lines.js");
			assert(duk_pcompile_lstring_filename(h, DUK_COMPILE_EVAL, t, n) == 0);
			assert(duk_pcall(h, 0) == 0);
			const char *stack = duk_safe_to_string(h, -1);
			if (!strstr(stack, want)) { fprintf(stderr, "pass %d: %s lacks %s\n", pass, stack, want); return 1; }
			duk_destroy_heap(h);
		}
		free(t);
	}

	/* 5. Background compile: DONE only when the bytecode is in the cache;
	 * the UI thread then reads it. */
	char *bg = script(200 * 1024, 2, &len, &expect);
	stats(&s0);
	struct ciuki_js_job *job = ciuki_js_compile_start((const uint8_t *) bg, len, "https://example.test/bg.js");
	assert(job);
	for (int i = 0; i < 30000 && !ciuki_js_compile_finished(job); i++) {
		struct timespec d = { 0, 1000000 };
		nanosleep(&d, NULL);
	}
	assert(ciuki_js_compile_finished(job));
	ciuki_js_compile_release(job);
	assert(run(h1, bg, len, "https://example.test/bg.js", DUK_COMPILE_EVAL, &hit_ms, &v1, err, sizeof(err)) == 0);
	stats(&s1);
	assert(v1 == expect);
	assert(s1.jobs_ok == s0.jobs_ok + 1 && s1.hits == s0.hits + 1 && s1.misses == s0.misses);
	printf("background bytes=%zu ui_ms=%.2f job_max_ms=%llu\n", len, hit_ms, (unsigned long long) s1.job_max_ms);
	/* A text already cached starts no job (the content is DONE at once). */
	assert(ciuki_js_compile_start((const uint8_t *) bg, len, "https://example.test/bg.js") == NULL);
	/* Below the threshold: no job. */
	assert(ciuki_js_compile_start((const uint8_t *) bg, CIUKI_JS_BACKGROUND_MIN - 1, "short.js") == NULL);

	/* 6. A syntax error: the job fails, the UI thread compiles and reports it. */
	{
		char *bad = script(64 * 1024, 3, &len, NULL);
		memcpy(bad + len - 4, "(((", 3);
		stats(&s0);
		job = ciuki_js_compile_start((const uint8_t *) bad, len, "bad.js");
		assert(job);
		while (!ciuki_js_compile_finished(job)) { struct timespec d = { 0, 1000000 }; nanosleep(&d, NULL); }
		ciuki_js_compile_release(job);
		stats(&s1);
		assert(s1.jobs_failed == s0.jobs_failed + 1);
		assert(run(h1, bad, len, "bad.js", DUK_COMPILE_EVAL, NULL, NULL, err, sizeof(err)) != 0);
		assert(strstr(err, "SyntaxError"));
		free(bad);
	}

	/* 7. Prewarm, then the UI thread needs the text at once: it waits for
	 * the worker (a join) or finds it done, never compiles it again. */
	{
		char *warm = script(300 * 1024, 4, &len, &expect);
		stats(&s0);
		ciuki_js_compile_prewarm((const uint8_t *) warm, len, "web.js");
		assert(run(h2, warm, len, "web.js", DUK_COMPILE_EVAL, NULL, &v2, err, sizeof(err)) == 0 && v2 == expect);
		stats(&s1);
		assert(s1.hits == s0.hits + 1 && s1.misses == s0.misses);
		printf("prewarm joins=%llu\n", (unsigned long long) (s1.joins - s0.joins));
		free(warm);
	}

	/* 8. An abandoned job (the page closed): no leak, no store needed. */
	{
		char *gone = script(100 * 1024, 5, &len, NULL);
		job = ciuki_js_compile_start((const uint8_t *) gone, len, "gone.js");
		assert(job);
		ciuki_js_compile_release(job);
		free(gone);	/* the worker has its own copy */
		wait_jobs();
	}

	/* 9. The cache stays within its budget, least recently used out. */
	{
		stats(&s0);
		for (unsigned i = 0; i < 400; i++) {
			struct ciuki_js_cache_stats s;
			char name[32];
			char *t = script(48 * 1024, 100 + i, &len, &expect);
			snprintf(name, sizeof(name), "evict%u.js", i);
			assert(run(h1, t, len, name, DUK_COMPILE_EVAL, NULL, &v1, err, sizeof(err)) == 0 && v1 == expect);
			free(t);
			stats(&s);
			assert(s.bytes <= CIUKI_JS_CACHE_BYTES);
			if (s.evictions > s0.evictions + 4) break;
		}
		stats(&s1);
		assert(s1.evictions > s0.evictions);
		/* the 600 KB entry of test 1, used least recently, is gone */
		stats(&s0);
		assert(run(h1, big, len = strlen(big), "https://example.test/load.php?modules=a", DUK_COMPILE_EVAL, NULL, NULL, err, sizeof(err)) == 0);
		stats(&s1);
		assert(s1.misses == s0.misses + 1);
		printf("cache entries=%llu bytes=%llu evictions=%llu\n", (unsigned long long) s1.entries,
			(unsigned long long) s1.bytes, (unsigned long long) s1.evictions);
	}

	/* 10. fx-nsresponsive round 4: one hash, two texts of the same length
	 * and name (inline scripts share their name). Round 3 keyed the cache
	 * by a 64-bit FNV-1a hash alone, which a page can collide on purpose,
	 * so the second text ran the first one's bytecode. Every hit and join
	 * now compares the whole text. */
	{
		size_t la, lb;
		char *a = script(16 * 1024, 6, &la, &expect);
		char *b = script(16 * 1024, 6, &lb, NULL);
		assert(la == lb && !strcmp(a + la - 4, "R6;\n"));
		memcpy(b + lb - 4, "-1;\n", 4);	/* another text, value -1 */
		ciuki_js_test_hash = one_hash;
		stats(&s0);
		assert(run(h1, a, la, "inline", DUK_COMPILE_EVAL, NULL, &v1, err, sizeof(err)) == 0 && v1 == expect);
		assert(run(h2, b, lb, "inline", DUK_COMPILE_EVAL, NULL, &v2, err, sizeof(err)) == 0);
		if (v2 != -1) { fprintf(stderr, "collision: the second text ran the first one's bytecode (%g)\n", v2); return 1; }
		/* each text still hits its own entry */
		assert(run(h2, a, la, "inline", DUK_COMPILE_EVAL, NULL, &v1, err, sizeof(err)) == 0 && v1 == expect);
		assert(run(h1, b, lb, "inline", DUK_COMPILE_EVAL, NULL, &v2, err, sizeof(err)) == 0 && v2 == -1);
		/* the background compile of a colliding text is its own job */
		char *c = script(64 * 1024, 7, &len, &expect);
		char *d = script(64 * 1024, 7, &len, NULL);
		memcpy(d + len - 4, "-2;\n", 4);
		job = ciuki_js_compile_start((const uint8_t *) c, len, "inline");
		assert(job);
		while (!ciuki_js_compile_finished(job)) { struct timespec w = { 0, 1000000 }; nanosleep(&w, NULL); }
		ciuki_js_compile_release(job);
		assert(run(h1, d, len, "inline", DUK_COMPILE_EVAL, NULL, &v1, err, sizeof(err)) == 0 && v1 == -2);
		assert(run(h1, c, len, "inline", DUK_COMPILE_EVAL, NULL, &v1, err, sizeof(err)) == 0 && v1 == expect);
		stats(&s1);
		assert(s1.hits == s0.hits + 3 && s1.misses == s0.misses + 3);
		ciuki_js_test_hash = NULL;
		printf("collision distinct=ok\n");
		free(a); free(b); free(c); free(d);
	}

	duk_destroy_heap(h1);
	duk_destroy_heap(h2);
	free(big);
	free(bg);
	printf("js_bytecode_test: ok\n");
	return 0;
}
