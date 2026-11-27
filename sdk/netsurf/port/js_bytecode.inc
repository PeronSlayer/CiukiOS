/* SPDX-License-Identifier: MIT
 * fx-nsresponsive round 3: the process bytecode cache and the background
 * compile worker (js_bytecode.h). Included by duk_qjs.c, which owns QuickJS. */
#include <pthread.h>
#include <time.h>
#include "js_bytecode.h"

struct bc_entry {
	struct bc_entry *next;
	uint64_t hash;
	size_t len;		/* source length */
	int strict;
	char name[CIUKI_JS_NAME_MAX + 1];
	size_t size;		/* bytecode bytes */
	uint8_t bytes[];	/* the bytecode, then the source text (len bytes) */
};
struct ciuki_js_job {
	struct ciuki_js_job *next;
	unsigned refs;		/* the content and, while queued or running, the worker */
	bool done, ok, abandoned;
	uint64_t hash;
	size_t len;
	char name[CIUKI_JS_NAME_MAX + 1];
	char *src;		/* NUL-terminated copy, freed by the worker */
};

static pthread_mutex_t bc_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t bc_wake = PTHREAD_COND_INITIALIZER;
static pthread_cond_t bc_done = PTHREAD_COND_INITIALIZER;	/* a job finished */
static struct ciuki_js_job *bc_running;	/* the job the worker is compiling */
static struct bc_entry *bc_list;	/* most recently used first */
static struct ciuki_js_cache_stats bc_stats;
static struct ciuki_js_job *bc_queue, *bc_queue_tail;
static bool bc_worker_started, bc_worker_failed;

static bool bc_env(const char *name)
{
	const char *e = getenv(name);
	return !(e && *e == '0');
}
bool ciuki_js_cache_enabled(void)
{
	static int enabled = -1;
	if (enabled < 0) enabled = bc_env("CIUKI_NETSURF_JS_CACHE");
	return enabled;
}
bool ciuki_js_background_enabled(void)
{
	static int enabled = -1;
	if (enabled < 0) enabled = bc_env("CIUKI_NETSURF_JS_BACKGROUND") && ciuki_js_cache_enabled();
	return enabled;
}
/* fx-nsresponsive round 4: the lookup key's hash, eight bytes a step (a
 * byte-wise FNV-1a of the 809 KB module batch cost about 30 ms of the T23
 * model on the UI thread), with a slice point every 16 KiB. The hash only
 * finds candidates: a hit also compares the whole text (bc_same), so two
 * texts with one hash never share bytecode (round 3 trusted the 64-bit
 * FNV-1a, which a page can collide on purpose, and inline scripts share
 * names). */
#ifdef CIUKI_JS_BYTECODE_TEST
/* js_bytecode_test.c forces collisions with it. */
uint64_t (*ciuki_js_test_hash)(const char *src, size_t len);
#endif
static uint64_t bc_hash(const char *src, size_t len)
{
	static unsigned slice_calls;
	uint64_t h = 0xcbf29ce484222325ull ^ (uint64_t)len;
	size_t i = 0;
#ifdef CIUKI_JS_BYTECODE_TEST
	if (ciuki_js_test_hash) return ciuki_js_test_hash(src, len);
#endif
	for (; i + 8 <= len; i += 8) {
		uint64_t w;
		memcpy(&w, src + i, 8);
		h = (h ^ w) * 0x9e3779b97f4a7c15ull;
		h ^= h >> 29;
		if (!(i & 0x3fffu)) ciuki_turn_slice_every(&slice_calls, 0);
	}
	for (; i < len; i++) { h ^= (unsigned char)src[i]; h *= 0x100000001b3ull; }
	return h;
}
static void bc_name(char out[CIUKI_JS_NAME_MAX + 1], const char *name)
{
	size_t n = name ? strlen(name) : 0;
	if (n > CIUKI_JS_NAME_MAX) n = CIUKI_JS_NAME_MAX;
	if (n) memcpy(out, name, n);
	out[n] = 0;
}
/* bc_lock held. Moves a hit to the front. The whole text must match. */
static struct bc_entry *bc_find(uint64_t hash, size_t len, int strict, const char *name, const char *src)
{
	struct bc_entry **p;
	for (p = &bc_list; *p; p = &(*p)->next) {
		struct bc_entry *e = *p;
		if (e->hash == hash && e->len == len && e->strict == strict && !strcmp(e->name, name) &&
		    !memcmp(e->bytes + e->size, src, len)) {
			*p = e->next;
			e->next = bc_list;
			bc_list = e;
			return e;
		}
	}
	return NULL;
}
/* Takes a copy of bytes; drops the least recently used beyond the budget.
 * False: not kept (larger than the whole cache, or no memory). */
static bool bc_store(uint64_t hash, size_t len, int strict, const char *name, const uint8_t *bytes, size_t size,
	const char *src)
{
	struct bc_entry *e, **p;
	if (size > CIUKI_JS_CACHE_BYTES || len > CIUKI_JS_CACHE_BYTES - size) return false;
	e = malloc(sizeof(*e) + size + len);
	if (!e) return false;
	e->hash = hash; e->len = len; e->strict = strict; e->size = size;
	bc_name(e->name, name);
	memcpy(e->bytes, bytes, size);
	/* fx-nsresponsive round 4: the reader checksums the whole buffer in one
	 * loop before reading (3 MB for the 809 KB batch); this is process
	 * memory from this process's own writer, so the entry carries the
	 * value QuickJS-ng 0.18.0 reads as "no checksum" (JS_ReadObjectAtoms:
	 * UINT32_MAX after the version byte). */
	if (size >= 5) memset(e->bytes + 1, 0xff, 4);
	memcpy(e->bytes + size, src, len);
	size += len;	/* the budget counts the kept text too */
	pthread_mutex_lock(&bc_lock);
	if (bc_find(hash, len, strict, e->name, src)) {	/* stored meanwhile */
		pthread_mutex_unlock(&bc_lock);
		free(e);
		return true;
	}
	e->next = bc_list;
	bc_list = e;
	bc_stats.stores++; bc_stats.entries++; bc_stats.bytes += size;
	/* least recently used out (never the entry just kept) */
	while (bc_stats.bytes > CIUKI_JS_CACHE_BYTES && bc_list && bc_list->next) {
		for (p = &bc_list; (*p)->next; p = &(*p)->next) {}
		bc_stats.bytes -= (*p)->size + (*p)->len; bc_stats.entries--; bc_stats.evictions++;
		free(*p);
		*p = NULL;
	}
	pthread_mutex_unlock(&bc_lock);
	return true;
}
void ciuki_js_cache_stats_get(struct ciuki_js_cache_stats *out)
{
	pthread_mutex_lock(&bc_lock);
	*out = bc_stats;
	pthread_mutex_unlock(&bc_lock);
}
static void bc_job_put(struct ciuki_js_job *job);
/* bc_lock held: the queued or running job for this text, if any. */
static struct ciuki_js_job *bc_pending(uint64_t hash, size_t len, int strict, const char *name, const char *src)
{
	struct ciuki_js_job *job;
	if (strict) return NULL;	/* the worker compiles sloppy-mode scripts only */
	if (bc_running && !bc_running->abandoned && bc_running->hash == hash && bc_running->len == len &&
	    !strcmp(bc_running->name, name) && !memcmp(bc_running->src, src, len))
		return bc_running;
	for (job = bc_queue; job; job = job->next)
		if (!job->abandoned && job->hash == hash && job->len == len && !strcmp(job->name, name) &&
		    !memcmp(job->src, src, len))
			return job;
	return NULL;
}
/* UI thread (compile_body): the function bytecode of this exact text, or
 * JS_UNDEFINED. A text the worker is compiling (the start-up polyfill
 * before the first page) is waited for, not compiled a second time: on one
 * CPU the worker then has the processor, so the wait is at most the rest
 * of its compile. */
static JSValue bc_lookup(JSContext *ctx, const char *src, size_t len, int strict, const char *name)
{
	JSValue code = JS_UNDEFINED;
	struct bc_entry *e;
	struct ciuki_js_job *job;
	char key[CIUKI_JS_NAME_MAX + 1];
	if (len < CIUKI_JS_CACHE_MIN || !ciuki_js_cache_enabled()) return JS_UNDEFINED;
	bc_name(key, name);
	uint64_t hash = bc_hash(src, len);
	pthread_mutex_lock(&bc_lock);
	e = bc_find(hash, len, strict, key, src);
	if (!e && (job = bc_pending(hash, len, strict, key, src)) != NULL) {
		job->refs++;
		bc_stats.joins++;
		while (!job->done) pthread_cond_wait(&bc_done, &bc_lock);
		bc_job_put(job);
		e = bc_find(hash, len, strict, key, src);
	}
	if (e) {
		/* Trusted: written by this process (quickjs.h JS_READ_OBJ_BYTECODE). */
		code = JS_ReadObject(ctx, e->bytes, e->size, JS_READ_OBJ_BYTECODE);
		if (JS_IsException(code)) { JS_FreeValue(ctx, JS_GetException(ctx)); code = JS_UNDEFINED; }
	}
	if (JS_IsUndefined(code)) bc_stats.misses++; else bc_stats.hits++;
	pthread_mutex_unlock(&bc_lock);
	return code;
}
/* UI thread: keep what was just compiled. */
static void bc_keep(JSContext *ctx, const char *src, size_t len, int strict, const char *name, JSValueConst code)
{
	size_t size = 0;
	uint8_t *bytes;
	if (len < CIUKI_JS_CACHE_MIN || !ciuki_js_cache_enabled()) return;
	bytes = JS_WriteObject(ctx, &size, code, JS_WRITE_OBJ_BYTECODE);
	if (!bytes) { JS_FreeValue(ctx, JS_GetException(ctx)); return; }
	(void)bc_store(bc_hash(src, len), len, strict, name, bytes, size, src);
	js_free(ctx, bytes);
}

static uint64_t bc_now_ms(void)
{
	struct timespec t;
	if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
	return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
static void bc_job_put(struct ciuki_js_job *job)	/* bc_lock held */
{
	if (--job->refs) return;
	free(job->src);
	free(job);
}
#define BC_WORKER_STACK (512u * 1024u)
#define BC_WORKER_JS_STACK (256u * 1024u)
#define BC_WORKER_HEAP (48u * 1024u * 1024u)
static void *bc_worker(void *arg)
{
	JSRuntime *rt;
	JSContext *ctx;
	(void)arg;
#ifndef CIUKI_HOST
	/* <ciuki/priority.h>: THREAD_PRIORITY_BELOW_NORMAL, as the UI thread's
	 * own background phases (responsive.h). */
	(void)pthread_setschedprio(pthread_self(), -1);
#endif
	rt = JS_NewRuntime();
	ctx = rt ? JS_NewContext(rt) : NULL;
	if (rt) {
		JS_SetMemoryLimit(rt, BC_WORKER_HEAP);
		JS_SetMaxStackSize(rt, BC_WORKER_JS_STACK);
	}
	for (;;) {
		struct ciuki_js_job *job;
		pthread_mutex_lock(&bc_lock);
		while (!bc_queue) pthread_cond_wait(&bc_wake, &bc_lock);
		job = bc_queue;
		bc_queue = job->next;
		if (!bc_queue) bc_queue_tail = NULL;
		bool skip = job->abandoned || !ctx;
		bc_running = job;
		pthread_mutex_unlock(&bc_lock);
		bool ok = false;
		uint64_t start = bc_now_ms();
		if (!skip) {
			JSValue code = JS_Eval(ctx, job->src, job->len, job->name,
				JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
			if (JS_IsException(code)) {
				JS_FreeValue(ctx, JS_GetException(ctx));
			} else {
				size_t size = 0;
				uint8_t *bytes = JS_WriteObject(ctx, &size, code, JS_WRITE_OBJ_BYTECODE);
				JS_FreeValue(ctx, code);
				if (bytes) {
					ok = bc_store(job->hash, job->len, 0, job->name, bytes, size, job->src);
					js_free(ctx, bytes);
				} else {
					JS_FreeValue(ctx, JS_GetException(ctx));
				}
			}
			JS_RunGC(rt);
		}
		uint64_t spent = bc_now_ms() - start;
		pthread_mutex_lock(&bc_lock);
		bc_running = NULL;
		job->done = true;
		job->ok = ok;
		pthread_cond_broadcast(&bc_done);
		if (job->abandoned) bc_stats.jobs_abandoned++;
		else if (ok) bc_stats.jobs_ok++;
		else bc_stats.jobs_failed++;
		if (!skip && spent > bc_stats.job_max_ms) bc_stats.job_max_ms = spent;
		free(job->src);
		job->src = NULL;
		bc_job_put(job);
		pthread_mutex_unlock(&bc_lock);
	}
	return NULL;
}
static bool bc_worker_start(void)	/* bc_lock held */
{
	pthread_t thread;
	pthread_attr_t attr;
	int e;
	if (bc_worker_started || bc_worker_failed) return bc_worker_started;
	qm_progress_install();
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, BC_WORKER_STACK);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	e = pthread_create(&thread, &attr, bc_worker, NULL);
	pthread_attr_destroy(&attr);
	if (e) bc_worker_failed = true;
	else bc_worker_started = true;
	return bc_worker_started;
}
struct ciuki_js_job *ciuki_js_compile_start(const uint8_t *src, size_t len, const char *name)
{
	struct ciuki_js_job *job;
	char key[CIUKI_JS_NAME_MAX + 1];
	if (!src || len < CIUKI_JS_BACKGROUND_MIN || !ciuki_js_background_enabled()) return NULL;
	bc_name(key, name);
	uint64_t hash = bc_hash((const char *)src, len);
	pthread_mutex_lock(&bc_lock);
	if (bc_find(hash, len, 0, key, (const char *)src)) {	/* compiled before: the UI thread reads it */
		pthread_mutex_unlock(&bc_lock);
		return NULL;
	}
	pthread_mutex_unlock(&bc_lock);
	job = calloc(1, sizeof(*job));
	if (!job) return NULL;
	job->src = malloc(len + 1);
	if (!job->src) { free(job); return NULL; }
	/* fx-nsresponsive round 4: 64 KiB at a time with a UI slice point
	 * between (the first touch of a fresh 809 KB copy is 12 ms of the T23
	 * model on the host). */
	for (size_t at = 0; at < len; at += 65536) {
		static unsigned slice_calls;
		size_t n = len - at < 65536 ? len - at : 65536;
		memcpy(job->src + at, src + at, n);
		ciuki_turn_slice_every(&slice_calls, 0);
	}
	job->src[len] = 0;
	job->len = len;
	job->hash = hash;
	memcpy(job->name, key, sizeof(key));
	job->refs = 2;
	pthread_mutex_lock(&bc_lock);
	if (!bc_worker_start()) {
		pthread_mutex_unlock(&bc_lock);
		free(job->src);
		free(job);
		return NULL;
	}
	if (bc_queue_tail) bc_queue_tail->next = job; else bc_queue = job;
	bc_queue_tail = job;
	bc_stats.jobs++;
	if (len > bc_stats.job_bytes_max) bc_stats.job_bytes_max = len;
	pthread_cond_signal(&bc_wake);
	pthread_mutex_unlock(&bc_lock);
	return job;
}
bool ciuki_js_compile_finished(struct ciuki_js_job *job)
{
	bool done;
	if (!job) return true;
	pthread_mutex_lock(&bc_lock);
	done = job->done;
	pthread_mutex_unlock(&bc_lock);
	return done;
}
void ciuki_js_compile_release(struct ciuki_js_job *job)
{
	if (!job) return;
	pthread_mutex_lock(&bc_lock);
	job->abandoned = true;
	bc_job_put(job);
	pthread_mutex_unlock(&bc_lock);
}
void ciuki_js_compile_prewarm(const uint8_t *src, size_t len, const char *name)
{
	struct ciuki_js_job *job = ciuki_js_compile_start(src, len, name);
	if (!job) return;
	pthread_mutex_lock(&bc_lock);
	bc_job_put(job);	/* the worker's reference remains; not abandoned */
	pthread_mutex_unlock(&bc_lock);
}
