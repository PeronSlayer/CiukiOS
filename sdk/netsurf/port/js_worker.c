/* SPDX-License-Identifier: GPL-2.0-only
 * fx-browser2-js round 4: dedicated Workers (a second QuickJS-ng runtime in its own thread). See js_worker.h. */
#include "js_worker.h"
#include "js_memory.h"
#include "duk_qjs.h"
#include "quickjs.h"
#include "utils/errors.h"
#include "netsurf/misc.h"
#include "desktop/gui_internal.h"
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define TICK_MS 10
#define MAX_TIMERS 128
#define THREAD_STACK (512u * 1024u)
#define JS_STACK (256u * 1024u)

enum msg_kind { M_MESSAGE, M_ERROR, M_CONSOLE, M_IMPORT, M_EXIT };

struct msg {
	struct msg *next;
	enum msg_kind kind;
	int seq;
	size_t length;
	uint8_t data[];
};

struct timer {
	int id;
	bool used, repeat;
	uint64_t due, interval;
};

struct worker {
	struct worker *next;
	void *owner;
	duk_context *ctx;
	int id;
	pthread_t thread;
	bool started, joined;
	bool detached;		/* the window is gone: nothing is delivered */
	pthread_mutex_t lock;
	pthread_cond_t cond;
	struct msg *in_head, *in_tail, *out_head, *out_tail;
	unsigned in_count;
	volatile bool terminate, closing;
	bool finished;
	/* the answer to a pending importScripts */
	int reply_seq;
	bool reply_ready;
	char *reply_text;
	size_t reply_length;
	int import_seq;
	/* run parameters (read by the thread) */
	char *source, *url, *origin, *name, *user_agent, *language;
	size_t source_length;
	bool module;
	/* thread state */
	struct timer timers[MAX_TIMERS];
	uint64_t t0;
	size_t reserved;
};

static struct worker *workers;
static bool ticking, in_tick;

static uint64_t now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t) ts.tv_sec * 1000u + (uint64_t) ts.tv_nsec / 1000000u;
}

/* ---- queues -------------------------------------------------------------------------------------------------------- */

static struct msg *msg_new(enum msg_kind kind, int seq, const void *data, size_t length)
{
	struct msg *m = malloc(sizeof(*m) + length + 1);
	if (!m) return NULL;
	m->next = NULL;
	m->kind = kind;
	m->seq = seq;
	m->length = length;
	if (length) memcpy(m->data, data, length);
	m->data[length] = 0;
	return m;
}

static void push_out(struct worker *w, struct msg *m)
{
	if (!m) return;
	pthread_mutex_lock(&w->lock);
	m->next = NULL;
	if (w->out_tail) w->out_tail->next = m; else w->out_head = m;
	w->out_tail = m;
	pthread_mutex_unlock(&w->lock);
}

static void free_msgs(struct msg *m)
{
	while (m) {
		struct msg *n = m->next;
		free(m);
		m = n;
	}
}

/* ---- the worker thread ---------------------------------------------------------------------------------------------- */

static struct worker *self(JSContext *ctx) { return JS_GetContextOpaque(ctx); }

static int interrupt(JSContext *ctx, void *opaque)
{
	struct worker *w = opaque;
	(void) ctx;
	return w->terminate;
}

static JSValue n_post(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	struct worker *w = self(ctx);
	size_t n = 0;
	uint8_t *p;
	(void) this_val;
	if (argc < 1 || (p = JS_GetArrayBuffer(ctx, &n, argv[0])) == NULL) return JS_ThrowTypeError(ctx, "post: an ArrayBuffer is required"); /* l10n-ignore: script-visible text, not interface */
	if (n > CIUKI_JS_WORKER_MESSAGE) return JS_ThrowRangeError(ctx, "The message is too large."); /* l10n-ignore: script-visible text, not interface */
	push_out(w, msg_new(M_MESSAGE, 0, p, n));
	return JS_UNDEFINED;
}

static JSValue n_serialize(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	size_t n = 0;
	uint8_t *p;
	JSValue r;
	(void) this_val;
	if (argc < 1) return JS_ThrowTypeError(ctx, "serialize: a value is required"); /* l10n-ignore: script-visible text, not interface */
	p = JS_WriteObject(ctx, &n, argv[0], JS_WRITE_OBJ_REFERENCE);
	if (!p) return JS_EXCEPTION;
	if (n > CIUKI_JS_WORKER_MESSAGE) { js_free(ctx, p); return JS_ThrowRangeError(ctx, "The message is too large."); } /* l10n-ignore: script-visible text, not interface */
	r = JS_NewArrayBufferCopy(ctx, p, n);
	js_free(ctx, p);
	return r;
}

static JSValue n_deserialize(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	size_t n = 0;
	uint8_t *p;
	(void) this_val;
	if (argc < 1 || (p = JS_GetArrayBuffer(ctx, &n, argv[0])) == NULL) return JS_ThrowTypeError(ctx, "deserialize: an ArrayBuffer is required"); /* l10n-ignore: script-visible text, not interface */
	return JS_ReadObject(ctx, p, n, JS_READ_OBJ_REFERENCE);
}

static JSValue n_set_timer(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	struct worker *w = self(ctx);
	int32_t id = 0;
	double ms = 0;
	int repeat = 0, i;
	(void) this_val;
	if (argc < 3) return JS_UNDEFINED;
	JS_ToInt32(ctx, &id, argv[0]);
	JS_ToFloat64(ctx, &ms, argv[1]);
	repeat = JS_ToBool(ctx, argv[2]);
	if (ms < 0 || ms != ms) ms = 0;
	if (repeat && ms < 4) ms = 4;
	for (i = 0; i < MAX_TIMERS; i++)
		if (!w->timers[i].used) {
			w->timers[i] = (struct timer) { id, true, repeat != 0, now_ms() + (uint64_t) ms, (uint64_t) ms };
			return JS_UNDEFINED;
		}
	return JS_ThrowRangeError(ctx, "Too many timers."); /* l10n-ignore: script-visible text, not interface */
}

static JSValue n_clear_timer(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	struct worker *w = self(ctx);
	int32_t id = 0;
	int i;
	(void) this_val;
	if (argc < 1) return JS_UNDEFINED;
	JS_ToInt32(ctx, &id, argv[0]);
	for (i = 0; i < MAX_TIMERS; i++)
		if (w->timers[i].used && w->timers[i].id == id) w->timers[i].used = false;
	return JS_UNDEFINED;
}

static JSValue n_log(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	struct worker *w = self(ctx);
	const char *level, *text;
	char *both;
	size_t ll, tl;
	(void) this_val;
	if (argc < 2) return JS_UNDEFINED;
	level = JS_ToCString(ctx, argv[0]);
	text = JS_ToCString(ctx, argv[1]);
	if (level && text) {
		ll = strlen(level);
		tl = strlen(text);
		if (tl > 8192) tl = 8192;
		both = malloc(ll + tl + 2);
		if (both) {
			memcpy(both, level, ll + 1);
			memcpy(both + ll + 1, text, tl);
			push_out(w, msg_new(M_CONSOLE, 0, both, ll + 1 + tl));
			free(both);
		}
	}
	if (level) JS_FreeCString(ctx, level);
	if (text) JS_FreeCString(ctx, text);
	return JS_UNDEFINED;
}

static JSValue n_error(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	struct worker *w = self(ctx);
	const char *a[3] = { NULL, NULL, NULL };
	int i;
	size_t len[3] = { 0, 0, 0 }, total = 0;
	char *both;
	(void) this_val;
	for (i = 0; i < 3 && i < argc; i++) {
		a[i] = JS_ToCString(ctx, argv[i]);
		len[i] = a[i] ? strlen(a[i]) : 0;
		if (len[i] > 4096) len[i] = 4096;
		total += len[i] + 1;
	}
	both = malloc(total + 4);
	if (both) {
		size_t at = 0;
		for (i = 0; i < 3; i++) {
			if (a[i]) memcpy(both + at, a[i], len[i]);
			at += len[i];
			both[at++] = 0;
		}
		push_out(w, msg_new(M_ERROR, 0, both, at));
		free(both);
	}
	for (i = 0; i < 3; i++) if (a[i]) JS_FreeCString(ctx, a[i]);
	return JS_UNDEFINED;
}

static JSValue n_close(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	(void) this_val; (void) argc; (void) argv;
	self(ctx)->closing = true;
	return JS_UNDEFINED;
}

static JSValue n_random(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	int32_t n = 0;
	uint8_t buf[256], *big;
	JSValue r;
	(void) this_val;
	if (argc < 1 || JS_ToInt32(ctx, &n, argv[0]) || n < 0 || n > 65536) return JS_ThrowRangeError(ctx, "random: bad length"); /* l10n-ignore: script-visible text, not interface */
	big = malloc((size_t) n + 1);
	if (!big) return JS_ThrowOutOfMemory(ctx);
	for (int32_t at = 0; at < n; at += (int32_t) sizeof(buf)) {
		size_t chunk = (size_t) (n - at) < sizeof(buf) ? (size_t) (n - at) : sizeof(buf);
		if (getentropy(buf, chunk) != 0) { free(big); return JS_ThrowInternalError(ctx, "no entropy"); } /* l10n-ignore: script-visible text, not interface */
		memcpy(big + at, buf, chunk);
	}
	r = JS_NewArrayBufferCopy(ctx, big, (size_t) n);
	free(big);
	return r;
}

static JSValue n_now(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	(void) this_val; (void) argc; (void) argv;
	return JS_NewFloat64(ctx, (double) (now_ms() - self(ctx)->t0));
}

/* importScripts: ask the page for the text and wait (the page answers from its fetch(); at most 15 s) */
static JSValue n_sync_import(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	struct worker *w = self(ctx);
	const char *url;
	int seq;
	struct timespec until;
	JSValue r = JS_NULL;
	(void) this_val;
	if (argc < 1 || !(url = JS_ToCString(ctx, argv[0]))) return JS_NULL;
	pthread_mutex_lock(&w->lock);
	seq = ++w->import_seq;
	w->reply_ready = false;
	pthread_mutex_unlock(&w->lock);
	push_out(w, msg_new(M_IMPORT, seq, url, strlen(url)));
	JS_FreeCString(ctx, url);
	clock_gettime(CLOCK_REALTIME, &until);
	until.tv_sec += CIUKI_JS_WORKER_IMPORT_MS / 1000u;
	pthread_mutex_lock(&w->lock);
	while (!(w->reply_ready && w->reply_seq == seq) && !w->terminate) {
		if (pthread_cond_timedwait(&w->cond, &w->lock, &until) == ETIMEDOUT) break;
	}
	if (w->reply_ready && w->reply_seq == seq && w->reply_text)
		r = JS_NewStringLen(ctx, w->reply_text, w->reply_length);
	free(w->reply_text);
	w->reply_text = NULL;
	w->reply_ready = false;
	pthread_mutex_unlock(&w->lock);
	return r;
}

#include "js_worker_prelude.inc"

static void report(struct worker *w, JSContext *ctx, JSValue ex)
{
	/* an exception no handler took: tell the page (message, file, stack) */
	JSValue stack = JS_GetPropertyStr(ctx, ex, "stack"), msg = JS_GetPropertyStr(ctx, ex, "message");
	const char *s = JS_IsUndefined(stack) ? NULL : JS_ToCString(ctx, stack), *m = JS_ToCString(ctx, JS_IsUndefined(msg) ? ex : msg);
	size_t ml = m ? strlen(m) : 0, sl = s ? strlen(s) : 0, ul = strlen(w->url ? w->url : "");
	char *both = malloc(ml + sl + ul + 4);
	if (both) {
		size_t at = 0;
		if (ml > 4096) ml = 4096;
		if (sl > 4096) sl = 4096;
		memcpy(both, m ? m : "", ml); at += ml; both[at++] = 0;
		memcpy(both + at, w->url ? w->url : "", ul); at += ul; both[at++] = 0;
		memcpy(both + at, s ? s : "", sl); at += sl; both[at++] = 0;
		push_out(w, msg_new(M_ERROR, 0, both, at));
		free(both);
	}
	if (s) JS_FreeCString(ctx, s);
	if (m) JS_FreeCString(ctx, m);
	JS_FreeValue(ctx, stack);
	JS_FreeValue(ctx, msg);
}

static void drain_jobs(struct worker *w, JSContext *ctx)
{
	JSContext *c;
	int r;
	while ((r = JS_ExecutePendingJob(JS_GetRuntime(ctx), &c)) > 0 && !w->terminate)
		;
	if (r < 0) {
		JSValue ex = JS_GetException(c ? c : ctx);
		report(w, ctx, ex);
		JS_FreeValue(ctx, ex);
	}
}

static void call_global(struct worker *w, JSContext *ctx, const char *name, int argc, JSValue *argv)
{
	JSValue g = JS_GetGlobalObject(ctx), f = JS_GetPropertyStr(ctx, g, name), r;
	if (JS_IsFunction(ctx, f)) {
		r = JS_Call(ctx, f, JS_UNDEFINED, argc, argv);
		if (JS_IsException(r)) {
			JSValue ex = JS_GetException(ctx);
			if (!w->terminate) report(w, ctx, ex);
			JS_FreeValue(ctx, ex);
		}
		JS_FreeValue(ctx, r);
	}
	JS_FreeValue(ctx, f);
	JS_FreeValue(ctx, g);
	drain_jobs(w, ctx);
}

static void install(JSContext *ctx, JSValue obj, const char *name, JSCFunction *fn, int argc)
{
	JS_SetPropertyStr(ctx, obj, name, JS_NewCFunction(ctx, fn, name, argc));
}

static void *thread_main(void *arg)
{
	struct worker *w = arg;
	JSRuntime *rt = JS_NewRuntime();
	JSContext *ctx = rt ? JS_NewContext(rt) : NULL;

	w->t0 = now_ms();
	if (ctx) {
		JSValue g, obj, init, r;
		JS_SetMemoryLimit(rt, CIUKI_JS_WORKER_HEAP);
		JS_SetMaxStackSize(rt, JS_STACK);
		JS_SetInterruptHandler(rt, interrupt, w);
		JS_SetContextOpaque(ctx, w);
		g = JS_GetGlobalObject(ctx);
		obj = JS_NewObject(ctx);
		install(ctx, obj, "post", n_post, 1);
		install(ctx, obj, "serialize", n_serialize, 1);
		install(ctx, obj, "deserialize", n_deserialize, 1);
		install(ctx, obj, "setTimer", n_set_timer, 3);
		install(ctx, obj, "clearTimer", n_clear_timer, 1);
		install(ctx, obj, "log", n_log, 2);
		install(ctx, obj, "error", n_error, 3);
		install(ctx, obj, "close", n_close, 0);
		install(ctx, obj, "random", n_random, 1);
		install(ctx, obj, "now", n_now, 0);
		install(ctx, obj, "syncImport", n_sync_import, 1);
		JS_SetPropertyStr(ctx, g, "__w", obj);
		init = JS_NewObject(ctx);
		JS_SetPropertyStr(ctx, init, "url", JS_NewString(ctx, w->url));
		JS_SetPropertyStr(ctx, init, "origin", JS_NewString(ctx, w->origin));
		JS_SetPropertyStr(ctx, init, "name", JS_NewString(ctx, w->name));
		JS_SetPropertyStr(ctx, init, "userAgent", JS_NewString(ctx, w->user_agent));
		JS_SetPropertyStr(ctx, init, "language", JS_NewString(ctx, w->language));
		JS_SetPropertyStr(ctx, g, "__winit", init);
		JS_FreeValue(ctx, g);
		r = JS_Eval(ctx, worker_prelude, sizeof(worker_prelude) - 1, "worker-prelude.js", JS_EVAL_TYPE_GLOBAL);
		if (JS_IsException(r)) {
			JSValue ex = JS_GetException(ctx);
			report(w, ctx, ex);
			JS_FreeValue(ctx, ex);
		}
		JS_FreeValue(ctx, r);
		if (!w->terminate) {
			r = JS_Eval(ctx, w->source, w->source_length, w->url,
					w->module ? JS_EVAL_TYPE_MODULE : JS_EVAL_TYPE_GLOBAL);
			if (JS_IsException(r)) {
				JSValue ex = JS_GetException(ctx);
				if (!w->terminate) {
					/* HTML "run a worker": an uncaught error of the script is reported at the Worker object; the
					 * worker stays alive and keeps handling events */
					JSValue g2 = JS_GetGlobalObject(ctx), rep = JS_GetPropertyStr(ctx, g2, "__report");
					if (JS_IsFunction(ctx, rep)) {
						JSValue rr = JS_Call(ctx, rep, JS_UNDEFINED, 1, &ex);
						JS_FreeValue(ctx, rr);
					} else {
						report(w, ctx, ex);
					}
					JS_FreeValue(ctx, rep);
					JS_FreeValue(ctx, g2);
				}
				JS_FreeValue(ctx, ex);
			}
			JS_FreeValue(ctx, r);
			drain_jobs(w, ctx);
		}
		/* the event loop (HTML 8.1.7: tasks, microtask checkpoints, timers) */
		while (!w->terminate && !w->closing) {
			uint64_t now = now_ms(), next = 0;
			bool fired = false, have_next = false;
			struct msg *m;
			int i;
			/* the due timer with the earliest deadline first, creation order among equals (HTML 8.6: timers run in the
			 * order of their time, the one set first winning a tie) */
			{
				int best = -1;
				for (i = 0; i < MAX_TIMERS; i++) {
					struct timer *t = &w->timers[i];
					if (!t->used || t->due > now) continue;
					if (best < 0 || t->due < w->timers[best].due || (t->due == w->timers[best].due && t->id < w->timers[best].id))
						best = i;
				}
				if (best >= 0) {
					struct timer *t = &w->timers[best];
					JSValue id = JS_NewInt32(ctx, t->id);
					if (t->repeat) t->due = now + t->interval; else t->used = false;
					call_global(w, ctx, "__fire", 1, &id);
					fired = true;
				}
			}
			pthread_mutex_lock(&w->lock);
			m = w->in_head;
			if (m) {
				w->in_head = m->next;
				if (!w->in_head) w->in_tail = NULL;
				w->in_count--;
			}
			pthread_mutex_unlock(&w->lock);
			if (m) {
				JSValue ab = JS_NewArrayBufferCopy(ctx, m->data, m->length);
				free(m);
				call_global(w, ctx, "__deliver", 1, &ab);
				JS_FreeValue(ctx, ab);
				continue;
			}
			if (fired) continue;
			for (i = 0; i < MAX_TIMERS; i++)
				if (w->timers[i].used && (!have_next || w->timers[i].due < next)) { next = w->timers[i].due; have_next = true; }
			pthread_mutex_lock(&w->lock);
			if (!w->in_head && !w->terminate && !w->closing) {
				if (have_next) {
					struct timespec ts;
					uint64_t wait = next > now_ms() ? next - now_ms() : 0;
					clock_gettime(CLOCK_REALTIME, &ts);
					ts.tv_sec += (time_t) (wait / 1000u);
					ts.tv_nsec += (long) (wait % 1000u) * 1000000L;
					if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
					pthread_cond_timedwait(&w->cond, &w->lock, &ts);
				} else {
					pthread_cond_wait(&w->cond, &w->lock);
				}
			}
			pthread_mutex_unlock(&w->lock);
		}
		JS_FreeContext(ctx);
	}
	if (rt) JS_FreeRuntime(rt);
	push_out(w, msg_new(M_EXIT, 0, NULL, 0));
	pthread_mutex_lock(&w->lock);
	w->finished = true;
	pthread_mutex_unlock(&w->lock);
	return NULL;
}

/* ---- the page side -------------------------------------------------------------------------------------------------- */

static void emit(struct worker *w, const char *kind, const struct msg *m)
{
	duk_context *ctx = w->ctx;
	int n = 2;
	if (w->detached || ctx == NULL) return;
	duk_push_global_object(ctx);
	duk_get_prop_string(ctx, -1, CIUKI_JS_WORKER_HANDLER);
	duk_push_int(ctx, w->id);
	duk_push_string(ctx, kind);
	if (m && m->kind == M_MESSAGE) {
		if (duk_qjs_deserialize(ctx, m->data, m->length) != 0) {
			duk_pop_n(ctx, 2);
			duk_push_int(ctx, w->id);
			duk_push_string(ctx, "messageerror");
		} else {
			n++;
		}
	} else if (m && (m->kind == M_ERROR || m->kind == M_CONSOLE)) {
		const char *p = (const char *) m->data, *end = p + m->length;
		int parts = m->kind == M_ERROR ? 3 : 2, i;
		for (i = 0; i < parts; i++) {
			size_t l = p < end ? strnlen(p, (size_t) (end - p)) : 0;
			duk_push_lstring(ctx, p, l);
			p += l + 1;
			n++;
		}
	} else if (m && m->kind == M_IMPORT) {
		duk_push_int(ctx, m->seq);
		duk_push_lstring(ctx, (const char *) m->data, m->length);
		n += 2;
	}
	(void) duk_pcall(ctx, n);
	duk_pop_2(ctx);
}

static void destroy(struct worker *w)
{
	if (w->started && !w->joined) {
		pthread_join(w->thread, NULL);
		w->joined = true;
	}
	free_msgs(w->in_head);
	free_msgs(w->out_head);
	free(w->source); free(w->url); free(w->origin); free(w->name); free(w->user_agent); free(w->language);
	free(w->reply_text);
	pthread_mutex_destroy(&w->lock);
	pthread_cond_destroy(&w->cond);
	ciuki_js_unreserve(w->reserved);
	free(w);
}

static void collect(void)
{
	struct worker **p = &workers;
	while (*p) {
		struct worker *w = *p;
		bool done;
		pthread_mutex_lock(&w->lock);
		done = (w->finished || !w->started) && !w->out_head && (w->terminate || w->detached || w->finished);
		pthread_mutex_unlock(&w->lock);
		if (done) {
			*p = w->next;
			destroy(w);
		} else {
			p = &w->next;
		}
	}
}

static void tick(void *unused)
{
	struct worker *w, *next;
	(void) unused;
	ticking = false;
	in_tick = true;
	for (w = workers; w; w = next) {
		struct msg *m;
		next = w->next;
		for (;;) {
			pthread_mutex_lock(&w->lock);
			m = w->out_head;
			if (m) {
				w->out_head = m->next;
				if (!w->out_head) w->out_tail = NULL;
			}
			pthread_mutex_unlock(&w->lock);
			if (!m) break;
			switch (m->kind) {
			case M_MESSAGE: emit(w, "message", m); break;
			case M_ERROR: emit(w, "error", m); break;
			case M_CONSOLE: emit(w, "console", m); break;
			case M_IMPORT: emit(w, "import", m); break;
			case M_EXIT: emit(w, "exit", NULL); break;
			}
			free(m);
		}
	}
	in_tick = false;
	collect();
	if (workers && !ticking) {
		ticking = true;
		guit->misc->schedule(TICK_MS, tick, NULL);
	}
}

static unsigned count_owner(void *owner)
{
	unsigned n = 0;
	struct worker *w;
	for (w = workers; w; w = w->next)
		if (w->owner == owner && !w->terminate) n++;
	return n;
}

unsigned ciuki_js_worker_count(void)
{
	unsigned n = 0;
	struct worker *w;
	for (w = workers; w; w = w->next)
		if (!w->terminate) n++;
	return n;
}

static struct worker *find(void *owner, int id)
{
	struct worker *w;
	for (w = workers; w; w = w->next)
		if (w->owner == owner && w->id == id) return w;
	return NULL;
}

int ciuki_js_worker_create(void *owner, struct duk_hthread *ctx, int id, const char **why)
{
	struct worker *w;
	*why = "The worker could not be created."; /* l10n-ignore: script-visible text, not interface */
	if (!owner) return -1;
	if (count_owner(owner) >= CIUKI_JS_WORKER_PER_WINDOW || ciuki_js_worker_count() >= CIUKI_JS_WORKER_TOTAL) {
		*why = "Too many workers are running."; /* l10n-ignore: script-visible text, not interface */
		return -1;
	}
	if (!ciuki_js_reserve(CIUKI_JS_WORKER_HEAP)) {
		*why = "Not enough memory for another worker."; /* l10n-ignore: script-visible text, not interface */
		return -1;
	}
	w = calloc(1, sizeof(*w));
	if (!w) {
		ciuki_js_unreserve(CIUKI_JS_WORKER_HEAP);
		return -1;
	}
	w->reserved = CIUKI_JS_WORKER_HEAP;
	w->owner = owner;
	w->ctx = ctx;
	w->id = id;
	pthread_mutex_init(&w->lock, NULL);
	pthread_cond_init(&w->cond, NULL);
	w->next = workers;
	workers = w;
	if (!ticking) {
		ticking = true;
		guit->misc->schedule(TICK_MS, tick, NULL);
	}
	return 0;
}

static char *dup_or(const char *s, const char *fallback) { return strdup(s ? s : fallback); }

int ciuki_js_worker_run(void *owner, int id, const char *source, size_t length, const char *url, const char *origin,
			const char *name, const char *user_agent, const char *language, int module, const char **why)
{
	struct worker *w = find(owner, id);
	pthread_attr_t attr;
	int e;
	*why = "The worker could not be started."; /* l10n-ignore: script-visible text, not interface */
	if (!w || w->started || w->terminate) return -1;
	w->source = malloc(length + 1);
	if (!w->source) return -1;
	memcpy(w->source, source, length);
	w->source[length] = 0;
	w->source_length = length;
	w->url = dup_or(url, "");
	w->origin = dup_or(origin, "null");
	w->name = dup_or(name, "");
	w->user_agent = dup_or(user_agent, "");
	w->language = dup_or(language, "en");
	w->module = module != 0;
	if (!w->url || !w->origin || !w->name || !w->user_agent || !w->language) return -1;
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, THREAD_STACK);
	e = pthread_create(&w->thread, &attr, thread_main, w);
	pthread_attr_destroy(&attr);
	if (e != 0) {
		*why = "A worker thread could not be created."; /* l10n-ignore: script-visible text, not interface */
		return -1;
	}
	w->started = true;
	return 0;
}

int ciuki_js_worker_post(void *owner, int id, struct duk_hthread *ctx, int idx, const char **why)
{
	struct worker *w = find(owner, id);
	size_t n = 0;
	uint8_t *buf;
	struct msg *m;
	*why = "DataCloneError"; /* l10n-ignore: DOMException name */
	if (!w || w->terminate || w->detached) return -2;
	buf = duk_qjs_serialize(ctx, idx, &n);
	if (!buf) return -1;
	if (n > CIUKI_JS_WORKER_MESSAGE) { free(buf); *why = "DataCloneError"; return -1; } /* l10n-ignore: DOMException name */
	m = msg_new(M_MESSAGE, 0, buf, n);
	free(buf);
	if (!m) return -2;
	pthread_mutex_lock(&w->lock);
	if (w->in_count >= CIUKI_JS_WORKER_PENDING || w->closing) {
		pthread_mutex_unlock(&w->lock);
		free(m);
		return -2;
	}
	if (w->in_tail) w->in_tail->next = m; else w->in_head = m;
	w->in_tail = m;
	w->in_count++;
	pthread_cond_signal(&w->cond);
	pthread_mutex_unlock(&w->lock);
	return 0;
}

void ciuki_js_worker_reply(void *owner, int id, int seq, const char *text, size_t length)
{
	struct worker *w = find(owner, id);
	if (!w) return;
	pthread_mutex_lock(&w->lock);
	free(w->reply_text);
	w->reply_text = NULL;
	if (text) {
		w->reply_text = malloc(length + 1);
		if (w->reply_text) { memcpy(w->reply_text, text, length); w->reply_text[length] = 0; w->reply_length = length; }
	}
	w->reply_seq = seq;
	w->reply_ready = true;
	pthread_cond_broadcast(&w->cond);
	pthread_mutex_unlock(&w->lock);
}

static void stop(struct worker *w)
{
	pthread_mutex_lock(&w->lock);
	w->terminate = true;
	pthread_cond_broadcast(&w->cond);
	pthread_mutex_unlock(&w->lock);
}

void ciuki_js_worker_terminate(void *owner, int id)
{
	struct worker *w = find(owner, id);
	if (!w) return;
	w->detached = true;	/* terminate() is silent: no exit event either */
	stop(w);
}

void ciuki_js_worker_cancel(void *owner)
{
	struct worker *w;
	for (w = workers; w; w = w->next)
		if (w->owner == owner) {
			w->detached = true;
			stop(w);
		}
	(void) in_tick;
}
