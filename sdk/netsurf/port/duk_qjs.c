/* SPDX-License-Identifier: MIT
 * fx-browser2-js: the Duktape C API subset of NetSurf's JavaScript layer over
 * QuickJS-ng. See duk_qjs.h for the reasoning and sources.
 *
 * Model
 *  - A duk_context is one QuickJS context (the heap's main context, or one
 *    "thread" per window) with its own value stack. Stack indices work as in
 *    Duktape: >= 0 from the bottom of the current call frame, < 0 from the
 *    top. Every native function runs in a frame of its own, safe calls open a
 *    frame over their arguments.
 *  - Errors are longjmp()ed to the innermost catch point of the thread
 *    (duk_pcall, duk_safe_call, the native function trampoline), as Duktape
 *    does; an error with no catch point is fatal.
 *  - QuickJS runs a native function with the context it was created in, not
 *    the context of the calling script. The heap therefore records which
 *    thread is executing (heap->cur, set by every entry that can run script).
 *  - The strings handed out as const char * are kept in the stack slot they
 *    belong to and released with it.
 *  - Duktape pointers are numbers (an address fits a double on the 32-bit
 *    target and below 2^53 on the host). Hidden properties (key bytes starting
 *    with 0xFF) are non-enumerable properties whose name starts with U+E0FF.
 *  - Finalizers (duk_set_finalizer) are an object of a private class held by
 *    the object: when it dies the saved private pointers and the finalizer
 *    are queued and run at the next safe point, never inside QuickJS's
 *    collector.
 */
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quickjs.h"
#include "duk_qjs.h"

/* ---- types -------------------------------------------------------------- */

typedef struct duk_slot {
	JSValue v;
	const char *cs;		/* JS_ToCStringLen of v, kept until the slot goes */
	size_t cs_len;
} duk_slot;

typedef struct duk_catch {
	jmp_buf jb;
	struct duk_catch *prev;
	struct duk_hthread *saved_cur;
} duk_catch;

struct duk_heap;

struct duk_hthread {
	struct duk_heap *heap;
	JSContext *js;
	duk_slot *st;
	int top, cap, base;	/* absolute indices; base is index 0 of the frame */
	JSValue this_val;	/* this of the native call being run */
	duk_catch *catch;
	JSValue err;		/* the value being thrown */
	struct duk_hthread *next;	/* all threads of the heap */
	JSValue wrapper;	/* the thread object in the script world (weak) */
	int dead;
	int own_global;		/* the global object was replaced (duk_set_global_object) */
};

struct fin_job {
	struct fin_job *next;		/* the queue of jobs whose object died */
	struct fin_job *all_next, *all_prev;	/* every job whose object is alive */
	int linked, ran;		/* in that list; run by duk_destroy_heap while the object lives */
	duk_c_function fn;
	unsigned n;
	struct { char *key; double value; } kv[4];
};

struct duk_heap {
	JSRuntime *rt;
	duk_alloc_function af;
	duk_realloc_function rf;
	duk_free_function ff;
	void *udata;
	struct duk_hthread *main, *cur, *threads;
	JSClassID cls_thread, cls_fin;
	struct fin_job *fin_head, *fin_tail, *fin_all;
	int in_fin, dying, closing;
	struct duk_hthread *reap;	/* threads to free at a safe point */
	size_t mem_limit;
	void *probe;		/* this value that makes tramp() report its function */
	duk_c_function probe_fn;
};

#define HIDDEN_PREFIX "\xEE\x83\xBF"	/* U+E0FF: what a leading 0xFF becomes */

/* ---- memory ---------------------------------------------------------------- */

/* QuickJS wants calloc, malloc, free, realloc and usable_size. The Duktape
 * hooks are the NetSurf JavaScript ledger (port/js_memory.c). Each block has
 * a size header so that usable_size and realloc work. */
struct blk { size_t size; size_t pad; };

static void *qm_malloc(void *opaque, size_t size)
{
	struct duk_heap *h = opaque;
	struct blk *b = h->af(h->udata, size + sizeof(*b));
	if (!b) return NULL;
	b->size = size;
	return b + 1;
}

static void *qm_calloc(void *opaque, size_t count, size_t size)
{
	size_t total;
	void *p;
	if (size && count > (size_t) -1 / size) return NULL;
	total = count * size;
	p = qm_malloc(opaque, total);
	if (p) memset(p, 0, total);
	return p;
}

static void qm_free(void *opaque, void *ptr)
{
	struct duk_heap *h = opaque;
	if (ptr) h->ff(h->udata, (struct blk *) ptr - 1);
}

static void *qm_realloc(void *opaque, void *ptr, size_t size)
{
	struct duk_heap *h = opaque;
	struct blk *b;
	if (!ptr) return qm_malloc(opaque, size);
	if (size == 0) { qm_free(opaque, ptr); return NULL; }
	b = h->rf(h->udata, (struct blk *) ptr - 1, size + sizeof(*b));
	if (!b) return NULL;
	b->size = size;
	return b + 1;
}

static size_t qm_usable(const void *ptr)
{
	return ptr ? ((const struct blk *) ptr - 1)->size : 0;
}

/* ---- errors and slots ------------------------------------------------------ */

static void fatal(duk_context *d, JSValue v)
{
	const char *s = JS_ToCString(d->js, v);
	fprintf(stderr, "NetSurf JavaScript: uncaught error outside a protected call: %s\n",
			s ? s : "(unprintable)");
	abort();
}

static void throw_val(duk_context *d, JSValue v) __attribute__((noreturn));
static void throw_val(duk_context *d, JSValue v)
{
	duk_catch *c = d->catch;
	if (c == NULL)
		fatal(d, v);
	d->err = v;
	longjmp(c->jb, 1);
}

static void throw_exc(duk_context *d) __attribute__((noreturn));
static void throw_exc(duk_context *d)
{
	throw_val(d, JS_GetException(d->js));
}

static void throw_type(duk_context *d, const char *msg) __attribute__((noreturn));
static void throw_type(duk_context *d, const char *msg)
{
	JS_ThrowTypeError(d->js, "%s", msg);
	throw_exc(d);
}

static void grow(duk_context *d, int extra)
{
	if (d->top + extra > d->cap) {
		int cap = d->cap ? d->cap * 2 : 64;
		duk_slot *st;
		while (cap < d->top + extra) cap *= 2;
		st = realloc(d->st, (size_t) cap * sizeof(*st));
		if (!st) {
			JS_ThrowOutOfMemory(d->js);
			throw_exc(d);
		}
		d->st = st;
		d->cap = cap;
	}
}

static void slot_release(duk_context *d, duk_slot *s)
{
	if (s->cs) {
		JS_FreeCString(d->js, s->cs);
		s->cs = NULL;
	}
	JS_FreeValue(d->js, s->v);
	s->v = JS_UNDEFINED;
}

static void push(duk_context *d, JSValue v)	/* takes the reference */
{
	grow(d, 1);
	d->st[d->top].v = v;
	d->st[d->top].cs = NULL;
	d->top++;
}

static int absidx(duk_context *d, duk_idx_t idx)
{
	return idx >= 0 ? d->base + idx : d->top + idx;
}

static duk_slot *at(duk_context *d, duk_idx_t idx)
{
	int a = absidx(d, idx);
	if (a < d->base || a >= d->top) {
		JS_ThrowTypeError(d->js, "invalid stack index %d", idx);
		throw_exc(d);
	}
	return &d->st[a];
}

static duk_slot *at_opt(duk_context *d, duk_idx_t idx)	/* NULL when out of range */
{
	int a = absidx(d, idx);
	return a < d->base || a >= d->top ? NULL : &d->st[a];
}

static void unwind(duk_context *d, int abs_top)
{
	while (d->top > abs_top) {
		d->top--;
		slot_release(d, &d->st[d->top]);
	}
}

/* ---- strings ---------------------------------------------------------------- */

/* C bytes to a JS string: a 0xFF byte (the hidden-name prefix) becomes U+E0FF. */
static JSValue qs(duk_context *d, const char *s, size_t len)
{
	size_t i, n = 0;
	char *buf, *o;
	JSValue v;

	if (len == 0)
		return JS_NewStringLen(d->js, "", 0);
	if (!memchr(s, 0xFF, len))
		return JS_NewStringLen(d->js, s, len);
	for (i = 0; i < len; i++) n += (unsigned char) s[i] == 0xFF ? 3 : 1;
	buf = malloc(n);
	if (!buf) {
		JS_ThrowOutOfMemory(d->js);
		throw_exc(d);
	}
	for (i = 0, o = buf; i < len; i++) {
		if ((unsigned char) s[i] == 0xFF) {
			memcpy(o, HIDDEN_PREFIX, 3);
			o += 3;
		} else {
			*o++ = s[i];
		}
	}
	v = JS_NewStringLen(d->js, buf, n);
	free(buf);
	return v;
}

static JSAtom qa(duk_context *d, const char *s, size_t len)
{
	JSValue v = qs(d, s, len);
	JSAtom a;
	if (JS_IsException(v)) throw_exc(d);
	a = JS_ValueToAtom(d->js, v);
	JS_FreeValue(d->js, v);
	if (a == 0 /* JS_ATOM_NULL */) throw_exc(d);
	return a;
}

static const char *slot_cstring(duk_context *d, duk_slot *s, size_t *len)
{
	if (!s->cs) {
		s->cs = JS_ToCStringLen(d->js, &s->cs_len, s->v);
		if (!s->cs) throw_exc(d);
	}
	if (len) *len = s->cs_len;
	return s->cs;
}

/* ---- heap and threads ------------------------------------------------------- */

static struct duk_heap *heap_of(JSContext *ctx)
{
	return JS_GetRuntimeOpaque(JS_GetRuntime(ctx));
}

static int interrupt_cb(JSContext *ctx, void *opaque)
{
	extern duk_bool_t dukky_check_timeout(void *udata);
	struct duk_heap *h = opaque;
	(void) ctx;
	return h->dying ? 0 : dukky_check_timeout(h->udata) ? 1 : 0;
}

static void thread_free(struct duk_hthread *d)
{
	struct duk_heap *h = d->heap;
	struct duk_hthread **p;
	for (p = &h->threads; *p && *p != d; p = &(*p)->next) ;
	if (*p) *p = d->next;
	while (d->top > 0) {
		d->top--;
		slot_release(d, &d->st[d->top]);
	}
	JS_FreeValue(d->js, d->this_val);
	free(d->st);
	JS_FreeContext(d->js);
	free(d);
}

static void run_finalizers(struct duk_heap *h);

static void reap_threads(struct duk_heap *h)
{
	while (h->reap) {
		struct duk_hthread *d = h->reap;
		h->reap = d->next;
		d->next = NULL;
		thread_free(d);
	}
}

static void thread_wrapper_finalize(JSRuntime *rt, JSValue val)
{
	JSClassID cid;
	struct duk_hthread *d = JS_GetAnyOpaque(val, &cid);
	struct duk_heap *h = JS_GetRuntimeOpaque(rt);
	if (!d || cid != h->cls_thread) return;
	if (h->dying || h->closing || d == h->main) return;
	d->dead = 1;
	d->wrapper = JS_UNDEFINED;
	/* free at a safe point: move out of the live list into the reap list */
	{
		struct duk_hthread **p;
		for (p = &h->threads; *p && *p != d; p = &(*p)->next) ;
		if (*p) *p = d->next;
	}
	d->next = h->reap;
	h->reap = d;
}

static void fin_register(struct duk_heap *h, struct fin_job *j)
{
	j->all_prev = NULL;
	j->all_next = h->fin_all;
	if (h->fin_all) h->fin_all->all_prev = j;
	h->fin_all = j;
	j->linked = 1;
}

static void fin_unregister(struct duk_heap *h, struct fin_job *j)
{
	if (!j->linked) return;
	if (j->all_prev) j->all_prev->all_next = j->all_next; else h->fin_all = j->all_next;
	if (j->all_next) j->all_next->all_prev = j->all_prev;
	j->linked = 0;
}

static void fin_finalize(JSRuntime *rt, JSValue val)
{
	struct duk_heap *h = JS_GetRuntimeOpaque(rt);
	struct fin_job *j = JS_GetOpaque(val, h->cls_fin);
	if (!j) return;
	if (h->dying || j->ran) {
		unsigned i;
		fin_unregister(h, j);
		for (i = 0; i < j->n; i++) free(j->kv[i].key);
		free(j);
		return;
	}
	fin_unregister(h, j);
	j->next = NULL;
	if (h->fin_tail) h->fin_tail->next = j; else h->fin_head = j;
	h->fin_tail = j;
}

duk_context *duk_create_heap(duk_alloc_function alloc_func,
		duk_realloc_function realloc_func, duk_free_function free_func,
		void *heap_udata, duk_fatal_function fatal_handler)
{
	JSMallocFunctions mf;
	struct duk_heap *h;
	struct duk_hthread *d;
	JSClassDef cd;

	(void) fatal_handler;
	if (!alloc_func || !realloc_func || !free_func) return NULL;
	h = calloc(1, sizeof(*h));
	if (!h) return NULL;
	h->af = alloc_func; h->rf = realloc_func; h->ff = free_func; h->udata = heap_udata;
	mf.js_calloc = qm_calloc; mf.js_malloc = qm_malloc; mf.js_free = qm_free;
	mf.js_realloc = qm_realloc; mf.js_malloc_usable_size = qm_usable;
	h->rt = JS_NewRuntime2(&mf, h);
	if (!h->rt) { free(h); return NULL; }
	JS_SetRuntimeOpaque(h->rt, h);
	/* the process stack is 1 MiB; leave the C code of the browser its share */
	JS_SetMaxStackSize(h->rt, 320 * 1024);
	JS_SetInterruptHandler(h->rt, interrupt_cb, h);
	JS_NewClassID(h->rt, &h->cls_thread);
	JS_NewClassID(h->rt, &h->cls_fin);
	memset(&cd, 0, sizeof(cd));
	cd.class_name = "DukThread";
	cd.finalizer = thread_wrapper_finalize;
	JS_NewClass(h->rt, h->cls_thread, &cd);
	cd.class_name = "DukFinalizer";
	cd.finalizer = fin_finalize;
	JS_NewClass(h->rt, h->cls_fin, &cd);
	d = calloc(1, sizeof(*d));
	if (!d) { JS_FreeRuntime(h->rt); free(h); return NULL; }
	d->heap = h;
	d->js = JS_NewContext(h->rt);
	if (!d->js) { free(d); JS_FreeRuntime(h->rt); free(h); return NULL; }
	d->this_val = JS_UNDEFINED;
	d->err = JS_UNDEFINED;
	d->wrapper = JS_UNDEFINED;
	JS_SetContextOpaque(d->js, d);
	h->main = d;
	h->threads = d;
	h->cur = d;
	return d;
}

static void run_one_finalizer(struct duk_heap *h, struct fin_job *j)
{
	duk_context *d = h->main;
	duk_catch c;
	unsigned i;
	int base = d->base, top = d->top;
	duk_catch *prev = d->catch;
	struct duk_hthread *saved = h->cur;

	c.prev = prev;
	c.saved_cur = saved;
	d->catch = &c;
	if (setjmp(c.jb) == 0) {
		JSValue o = JS_NewObject(d->js);
		for (i = 0; i < j->n; i++) {
			JSAtom a = qa(d, j->kv[i].key, strlen(j->kv[i].key));
			JS_DefinePropertyValue(d->js, o, a, JS_NewFloat64(d->js, j->kv[i].value),
					JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
			JS_FreeAtom(d->js, a);
		}
		d->base = d->top;
		push(d, o);
		h->cur = d;
		(void) j->fn(d);
	} else {
		JS_FreeValue(d->js, d->err);
		d->err = JS_UNDEFINED;
	}
	d->catch = prev;
	h->cur = saved;
	unwind(d, top);
	d->base = base;
	if (j->ran) return;		/* its object is still alive: the sentinel frees the job */
	for (i = 0; i < j->n; i++) free(j->kv[i].key);
	free(j);
}

static void run_finalizers(struct duk_heap *h)
{
	if (h->in_fin) return;
	h->in_fin = 1;
	while (h->fin_head) {
		struct fin_job *j = h->fin_head;
		h->fin_head = j->next;
		if (!h->fin_head) h->fin_tail = NULL;
		run_one_finalizer(h, j);
	}
	h->in_fin = 0;
}

void duk_gc(duk_context *d, duk_uint_t flags)
{
	struct duk_heap *h = d->heap;
	(void) flags;
	JS_RunGC(h->rt);
	reap_threads(h);
	run_finalizers(h);
}

void duk_destroy_heap(duk_context *d0)
{
	struct duk_heap *h;
	struct duk_hthread *d;
	if (!d0) return;
	h = d0->heap;
	/* Duktape runs every finalizer at destruction: collect, finalise what
	 * died, then free the objects with the heap still able to run them. */
	JS_RunGC(h->rt);
	run_finalizers(h);
	while (h->main->top > 0) {
		h->main->top--;
		slot_release(h->main, &h->main->st[h->main->top]);
	}
	for (d = h->threads; d; d = d->next)
		while (d->top > 0) { d->top--; slot_release(d, &d->st[d->top]); }
	JS_RunGC(h->rt);
	run_finalizers(h);
	reap_threads(h);
	/* Duktape finalises every object that is still alive. Free the window
	 * contexts first (their objects die and their finalizers queue), run the
	 * queue while the main context can still run it, then free the rest. */
	h->closing = 1;
	for (;;) {
		struct duk_hthread **p;
		for (p = &h->threads; *p && *p == h->main; p = &(*p)->next) ;
		if (!*p) break;
		d = *p;
		*p = d->next;
		JS_FreeValue(d->js, d->this_val);
		free(d->st);
		JS_FreeContext(d->js);
		free(d);
	}
	JS_RunGC(h->rt);
	run_finalizers(h);
	/* what is still referenced (from the main context) is finalised too */
	while (h->fin_all) {
		struct fin_job *j = h->fin_all;
		fin_unregister(h, j);
		j->ran = 1;
		run_one_finalizer(h, j);
	}
	h->dying = 1;
	while (h->threads) {
		d = h->threads;
		h->threads = d->next;
		JS_FreeValue(d->js, d->this_val);
		free(d->st);
		JS_FreeContext(d->js);
		free(d);
	}
	JS_FreeRuntime(h->rt);
	while (h->fin_head) {
		struct fin_job *j = h->fin_head;
		unsigned i;
		h->fin_head = j->next;
		for (i = 0; i < j->n; i++) free(j->kv[i].key);
		free(j);
	}
	free(h);
}

duk_idx_t duk_push_thread(duk_context *d)
{
	struct duk_heap *h = d->heap;
	struct duk_hthread *t;
	JSValue w;

	reap_threads(h);
	t = calloc(1, sizeof(*t));
	if (!t) {
		JS_ThrowOutOfMemory(d->js);
		throw_exc(d);
	}
	t->heap = h;
	t->js = JS_NewContext(h->rt);
	if (!t->js) {
		free(t);
		JS_ThrowOutOfMemory(d->js);
		throw_exc(d);
	}
	t->this_val = JS_UNDEFINED;
	t->err = JS_UNDEFINED;
	JS_SetContextOpaque(t->js, t);
	w = JS_NewObjectClass(d->js, h->cls_thread);
	if (JS_IsException(w)) {
		JS_FreeContext(t->js);
		free(t);
		throw_exc(d);
	}
	JS_SetOpaque(w, t);
	t->wrapper = w;	/* weak: the wrapper keeps the thread alive, not the reverse */
	t->next = h->threads;
	h->threads = t;
	push(d, w);
	return d->top - d->base - 1;
}

duk_context *duk_require_context(duk_context *d, duk_idx_t idx)
{
	duk_slot *s = at(d, idx);
	struct duk_hthread *t = JS_GetOpaque(s->v, d->heap->cls_thread);
	if (!t) throw_type(d, "not a thread");
	return t;
}

/* The thread's global object takes over the properties and the prototype of
 * the object on top of the stack (the window): QuickJS cannot replace a
 * context's global object. */
void duk_set_global_object(duk_context *d)
{
	JSContext *c = d->js;
	JSValue win = d->st[d->top - 1].v, g = JS_GetGlobalObject(c), proto;
	JSPropertyEnum *tab = NULL;
	uint32_t n = 0, i;

	if (JS_GetOwnPropertyNames(c, &tab, &n, win, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK) < 0) {
		JS_FreeValue(c, g);
		throw_exc(d);
	}
	for (i = 0; i < n; i++) {
		JSPropertyDescriptor desc;
		int r = JS_GetOwnProperty(c, &desc, win, tab[i].atom);
		if (r > 0) {
			int flags = desc.flags & (JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE | JS_PROP_ENUMERABLE);
			if (!JS_IsUndefined(desc.getter) || !JS_IsUndefined(desc.setter)) {
				JS_DefineProperty(c, g, tab[i].atom, JS_UNDEFINED, desc.getter, desc.setter,
						JS_PROP_HAS_GET | JS_PROP_HAS_SET | JS_PROP_HAS_CONFIGURABLE |
						JS_PROP_HAS_ENUMERABLE | flags);
			} else {
				JS_DefinePropertyValue(c, g, tab[i].atom, JS_DupValue(c, desc.value), flags);
			}
			JS_FreeValue(c, desc.value);
			JS_FreeValue(c, desc.getter);
			JS_FreeValue(c, desc.setter);
		}
	}
	JS_FreePropertyEnum(c, tab, n);
	proto = JS_GetPrototype(c, win);
	if (!JS_IsException(proto)) {
		JS_SetPrototype(c, g, proto);
		JS_FreeValue(c, proto);
	}
	JS_FreeValue(c, g);
	d->own_global = 1;
	duk_pop(d);
}

void duk_get_memory_functions(duk_context *d, duk_memory_functions *out)
{
	out->alloc_func = d->heap->af;
	out->realloc_func = d->heap->rf;
	out->free_func = d->heap->ff;
	out->udata = d->heap->udata;
}

void duk_qjs_set_memory_limit(duk_context *d, duk_size_t bytes)
{
	JS_SetMemoryLimit(d->heap->rt, bytes);
}

void duk_qjs_set_stack_limit(duk_context *d, duk_size_t bytes)
{
	JS_SetMaxStackSize(d->heap->rt, bytes);
}

/* ---- stack ---------------------------------------------------------------- */

duk_idx_t duk_normalize_index(duk_context *d, duk_idx_t idx)
{
	int a = absidx(d, idx);
	if (a < d->base || a >= d->top) {
		JS_ThrowTypeError(d->js, "invalid stack index %d", idx);
		throw_exc(d);
	}
	return a - d->base;
}

duk_idx_t duk_get_top(duk_context *d) { return d->top - d->base; }

void duk_set_top(duk_context *d, duk_idx_t idx)
{
	int a = idx >= 0 ? d->base + idx : d->top + idx;
	if (a < d->base) {
		JS_ThrowTypeError(d->js, "invalid top");
		throw_exc(d);
	}
	if (a < d->top) {
		unwind(d, a);
	} else {
		while (d->top < a) push(d, JS_UNDEFINED);
	}
}

void duk_pop_n(duk_context *d, duk_idx_t n)
{
	if (n < 0 || d->top - n < d->base) {
		JS_ThrowTypeError(d->js, "pop count out of range");
		throw_exc(d);
	}
	unwind(d, d->top - n);
}
void duk_pop(duk_context *d) { duk_pop_n(d, 1); }
void duk_pop_2(duk_context *d) { duk_pop_n(d, 2); }
void duk_pop_3(duk_context *d) { duk_pop_n(d, 3); }

void duk_dup(duk_context *d, duk_idx_t from)
{
	push(d, JS_DupValue(d->js, at(d, from)->v));
}

void duk_dup_top(duk_context *d) { duk_dup(d, -1); }

void duk_insert(duk_context *d, duk_idx_t to)
{
	int a = absidx(d, to);
	duk_slot top;
	if (a < d->base || a >= d->top) {
		JS_ThrowTypeError(d->js, "invalid insert index");
		throw_exc(d);
	}
	top = d->st[d->top - 1];
	memmove(&d->st[a + 1], &d->st[a], (size_t) (d->top - 1 - a) * sizeof(duk_slot));
	d->st[a] = top;
}

void duk_replace(duk_context *d, duk_idx_t to)
{
	int a = absidx(d, to);
	if (a < d->base || a >= d->top) {
		JS_ThrowTypeError(d->js, "invalid replace index");
		throw_exc(d);
	}
	if (a == d->top - 1) {
		duk_pop(d);
		return;
	}
	slot_release(d, &d->st[a]);
	d->st[a] = d->st[d->top - 1];
	d->top--;
}

void duk_remove(duk_context *d, duk_idx_t idx)
{
	int a = absidx(d, idx);
	if (a < d->base || a >= d->top) {
		JS_ThrowTypeError(d->js, "invalid remove index");
		throw_exc(d);
	}
	slot_release(d, &d->st[a]);
	memmove(&d->st[a], &d->st[a + 1], (size_t) (d->top - 1 - a) * sizeof(duk_slot));
	d->top--;
}

/* ---- push ---------------------------------------------------------------- */

void duk_push_undefined(duk_context *d) { push(d, JS_UNDEFINED); }
void duk_push_null(duk_context *d) { push(d, JS_NULL); }
void duk_push_boolean(duk_context *d, duk_bool_t v) { push(d, JS_NewBool(d->js, v != 0)); }
void duk_push_bool(duk_context *d, duk_bool_t v) { duk_push_boolean(d, v); }
void duk_push_number(duk_context *d, duk_double_t v) { push(d, JS_NewFloat64(d->js, v)); }
void duk_push_int(duk_context *d, duk_int_t v) { push(d, JS_NewInt32(d->js, v)); }
void duk_push_uint(duk_context *d, duk_uint_t v) { push(d, JS_NewUint32(d->js, v)); }
void duk_push_pointer(duk_context *d, void *p) { push(d, JS_NewFloat64(d->js, (double) (uintptr_t) p)); }

const char *duk_push_lstring(duk_context *d, const char *s, duk_size_t len)
{
	JSValue v = qs(d, s ? s : "", s ? len : 0);
	if (JS_IsException(v)) throw_exc(d);
	push(d, v);
	return slot_cstring(d, &d->st[d->top - 1], NULL);
}

const char *duk_push_string(duk_context *d, const char *s)
{
	if (!s) { duk_push_null(d); return NULL; }
	return duk_push_lstring(d, s, strlen(s));
}

const char *duk_push_sprintf(duk_context *d, const char *fmt, ...)
{
	char buf[256], *big = NULL;
	va_list ap;
	int n;
	const char *r;
	va_start(ap, fmt);
	n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n >= (int) sizeof(buf)) {
		big = malloc((size_t) n + 1);
		if (!big) { JS_ThrowOutOfMemory(d->js); throw_exc(d); }
		va_start(ap, fmt);
		vsnprintf(big, (size_t) n + 1, fmt, ap);
		va_end(ap);
	}
	r = duk_push_lstring(d, big ? big : buf, n < 0 ? 0 : (size_t) n);
	free(big);
	return r;
}

void duk_push_this(duk_context *d) { push(d, JS_DupValue(d->js, d->this_val)); }
/* A Duktape thread shares the global object of its creator until
 * duk_set_global_object: until then a thread's global is the main global. */
void duk_push_global_object(duk_context *d)
{
	duk_context *m = d->heap->main;
	push(d, JS_GetGlobalObject(d == m || d->own_global ? d->js : m->js));
}

duk_idx_t duk_push_object(duk_context *d)
{
	JSValue v = JS_NewObject(d->js);
	if (JS_IsException(v)) throw_exc(d);
	push(d, v);
	return d->top - d->base - 1;
}

duk_idx_t duk_push_array(duk_context *d)
{
	JSValue v = JS_NewArray(d->js);
	if (JS_IsException(v)) throw_exc(d);
	push(d, v);
	return d->top - d->base - 1;
}

/* the trampoline: a JS call of a C function of the duk_c_function kind */
static JSValue tramp(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv,
		int magic, JSValueConst *func_data)
{
	struct duk_heap *h = heap_of(ctx);
	duk_context *d = h->cur ? h->cur : JS_GetContextOpaque(ctx);
	double fp;
	int nargs, i, frame, saved_base;
	JSValue saved_this, result;
	duk_catch c;
	duk_catch *prev;
	duk_c_function fn;
	struct duk_hthread *saved_cur;
	duk_ret_t rc;

	(void) magic;
	JS_ToFloat64(ctx, &fp, func_data[0]);
	fn = (duk_c_function) (uintptr_t) fp;
	JS_ToInt32(ctx, &nargs, func_data[1]);
	if (h->probe && JS_VALUE_GET_PTR(this_val) == h->probe) {
		h->probe_fn = fn;
		return JS_UNDEFINED;
	}
	frame = d->top;
	saved_base = d->base;
	saved_this = d->this_val;
	prev = d->catch;
	saved_cur = h->cur;
	h->cur = d;
	d->this_val = JS_DupValue(d->js, this_val);
	d->base = frame;
	c.prev = prev;
	c.saved_cur = saved_cur;
	d->catch = &c;
	if (setjmp(c.jb) != 0) {
		/* an error: unwind and rethrow into the script */
		JSValue e = d->err;
		d->err = JS_UNDEFINED;
		d->catch = prev;
		unwind(d, frame);
		d->base = saved_base;
		JS_FreeValue(d->js, d->this_val);
		d->this_val = saved_this;
		h->cur = saved_cur;
		return JS_Throw(d->js, e);
	}
	if (nargs == DUK_VARARGS) {
		for (i = 0; i < argc; i++) push(d, JS_DupValue(d->js, argv[i]));
	} else {
		for (i = 0; i < nargs; i++)
			push(d, i < argc ? JS_DupValue(d->js, argv[i]) : JS_UNDEFINED);
	}
	rc = fn(d);
	if (rc > 0) {
		result = JS_DupValue(d->js, d->st[d->top - 1].v);
	} else if (rc == 0) {
		result = JS_UNDEFINED;
	} else {
		static const char *const names[] = { "Error", "EvalError", "RangeError",
			"ReferenceError", "SyntaxError", "TypeError", "URIError" };
		int code = -rc - 100;
		d->catch = prev;
		unwind(d, frame);
		d->base = saved_base;
		JS_FreeValue(d->js, d->this_val);
		d->this_val = saved_this;
		h->cur = saved_cur;
		if (code < 0 || code > 6) code = 0;
		if (code == 5) return JS_ThrowTypeError(d->js, "%s", "type error");
		if (code == 2) return JS_ThrowRangeError(d->js, "%s", "range error");
		if (code == 4) return JS_ThrowSyntaxError(d->js, "%s", "syntax error");
		return JS_ThrowPlainError(d->js, "%s", names[code]);
	}
	d->catch = prev;
	unwind(d, frame);
	d->base = saved_base;
	JS_FreeValue(d->js, d->this_val);
	d->this_val = saved_this;
	h->cur = saved_cur;
	return result;
}

duk_idx_t duk_push_c_function(duk_context *d, duk_c_function func, duk_idx_t nargs)
{
	JSValue data[2], f;
	data[0] = JS_NewFloat64(d->js, (double) (uintptr_t) func);
	data[1] = JS_NewInt32(d->js, nargs);
	f = JS_NewCFunctionData(d->js, tramp, nargs < 0 ? 0 : nargs, 0, 2, data);
	if (JS_IsException(f)) throw_exc(d);
	push(d, f);
	return d->top - d->base - 1;
}

static JSValue make_error(duk_context *d, duk_errcode_t code, const char *msg)
{
	JSValue v;
	switch (code) {
	case DUK_ERR_RANGE_ERROR: JS_ThrowRangeError(d->js, "%s", msg); break;
	case DUK_ERR_REFERENCE_ERROR: JS_ThrowReferenceError(d->js, "%s", msg); break;
	case DUK_ERR_SYNTAX_ERROR: JS_ThrowSyntaxError(d->js, "%s", msg); break;
	case DUK_ERR_TYPE_ERROR: JS_ThrowTypeError(d->js, "%s", msg); break;
	default: JS_ThrowPlainError(d->js, "%s", msg); break;
	}
	v = JS_GetException(d->js);
	return v;
}

duk_idx_t duk_push_error_object(duk_context *d, duk_errcode_t code, const char *fmt, ...)
{
	char buf[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	push(d, make_error(d, code, buf));
	return d->top - d->base - 1;
}

duk_ret_t duk_error(duk_context *d, duk_errcode_t code, const char *fmt, ...)
{
	char buf[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	throw_val(d, make_error(d, code, buf));
}

duk_ret_t duk_generic_error(duk_context *d, const char *fmt, ...)
{
	char buf[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	throw_val(d, make_error(d, DUK_ERR_ERROR, buf));
}

void *duk_push_buffer(duk_context *d, duk_size_t size, duk_bool_t dynamic)
{
	JSValue ab;
	size_t n = 0;
	uint8_t *zero, *p;
	(void) dynamic;
	zero = calloc(size ? size : 1, 1);
	if (!zero) { JS_ThrowOutOfMemory(d->js); throw_exc(d); }
	ab = JS_NewArrayBufferCopy(d->js, zero, size);
	free(zero);
	if (JS_IsException(ab)) throw_exc(d);
	p = JS_GetArrayBuffer(d->js, &n, ab);
	push(d, ab);
	return p;
}

void duk_push_buffer_object(duk_context *d, duk_idx_t idx, duk_size_t off, duk_size_t len, duk_uint_t flags)
{
	JSValue args[3], r;
	(void) flags;	/* only Uint8ClampedArray is used */
	args[0] = at(d, idx)->v;
	args[1] = JS_NewInt64(d->js, (int64_t) off);
	args[2] = JS_NewInt64(d->js, (int64_t) len);
	r = JS_NewTypedArray(d->js, 3, args, JS_TYPED_ARRAY_UINT8C);
	if (JS_IsException(r)) throw_exc(d);
	push(d, r);
}

const char *duk_push_context_dump(duk_context *d)
{
	char buf[64];
	snprintf(buf, sizeof(buf), "ctx: top=%d base=%d", d->top, d->base);
	return duk_push_string(d, buf);
}

/* ---- inspect ---------------------------------------------------------------- */

duk_int_t duk_get_type(duk_context *d, duk_idx_t idx)
{
	duk_slot *s = at_opt(d, idx);
	JSValue v;
	if (!s) return DUK_TYPE_NONE;
	v = s->v;
	if (JS_IsUndefined(v)) return DUK_TYPE_UNDEFINED;
	if (JS_IsNull(v)) return DUK_TYPE_NULL;
	if (JS_IsBool(v)) return DUK_TYPE_BOOLEAN;
	if (JS_IsNumber(v)) return DUK_TYPE_NUMBER;
	if (JS_IsString(v)) return DUK_TYPE_STRING;
	if (JS_IsObject(v)) return DUK_TYPE_OBJECT;
	return DUK_TYPE_UNDEFINED;
}

duk_bool_t duk_check_type(duk_context *d, duk_idx_t idx, duk_int_t type) { return duk_get_type(d, idx) == type; }
duk_bool_t duk_is_undefined(duk_context *d, duk_idx_t idx) { return duk_get_type(d, idx) == DUK_TYPE_UNDEFINED; }
duk_bool_t duk_is_null(duk_context *d, duk_idx_t idx) { return duk_get_type(d, idx) == DUK_TYPE_NULL; }
duk_bool_t duk_is_boolean(duk_context *d, duk_idx_t idx) { return duk_get_type(d, idx) == DUK_TYPE_BOOLEAN; }
duk_bool_t duk_is_number(duk_context *d, duk_idx_t idx) { return duk_get_type(d, idx) == DUK_TYPE_NUMBER; }
duk_bool_t duk_is_string(duk_context *d, duk_idx_t idx) { return duk_get_type(d, idx) == DUK_TYPE_STRING; }

duk_bool_t duk_get_boolean(duk_context *d, duk_idx_t idx)
{
	duk_slot *s = at_opt(d, idx);
	return s && JS_IsBool(s->v) ? JS_VALUE_GET_BOOL(s->v) : 0;
}
duk_bool_t duk_get_bool(duk_context *d, duk_idx_t idx) { return duk_get_boolean(d, idx); }

duk_double_t duk_get_number(duk_context *d, duk_idx_t idx)
{
	duk_slot *s = at_opt(d, idx);
	double r = 0;
	if (s && JS_IsNumber(s->v)) JS_ToFloat64(d->js, &r, s->v);
	return r;
}

duk_int_t duk_get_int(duk_context *d, duk_idx_t idx)
{
	double r = duk_get_number(d, idx);
	if (r != r) return 0;
	if (r >= 2147483647.0) return 2147483647;
	if (r <= -2147483648.0) return (-2147483647 - 1);
	return (duk_int_t) r;
}

duk_uint_t duk_get_uint(duk_context *d, duk_idx_t idx)
{
	double r = duk_get_number(d, idx);
	if (r != r || r <= 0) return 0;
	if (r >= 4294967295.0) return 4294967295u;
	return (duk_uint_t) r;
}

const char *duk_get_lstring(duk_context *d, duk_idx_t idx, duk_size_t *len)
{
	duk_slot *s = at_opt(d, idx);
	if (!s || !JS_IsString(s->v)) {
		if (len) *len = 0;
		return NULL;
	}
	return slot_cstring(d, s, len);
}
const char *duk_get_string(duk_context *d, duk_idx_t idx) { return duk_get_lstring(d, idx, NULL); }

void *duk_get_pointer(duk_context *d, duk_idx_t idx)
{
	duk_slot *s = at_opt(d, idx);
	double r = 0;
	if (!s || !JS_IsNumber(s->v)) return NULL;
	JS_ToFloat64(d->js, &r, s->v);
	return (void *) (uintptr_t) r;
}

void *duk_get_heapptr(duk_context *d, duk_idx_t idx)
{
	duk_slot *s = at_opt(d, idx);
	return s && JS_IsObject(s->v) ? JS_VALUE_GET_PTR(s->v) : NULL;
}

duk_size_t duk_get_length(duk_context *d, duk_idx_t idx)
{
	duk_slot *s = at_opt(d, idx);
	JSValue l;
	int64_t n = 0;
	if (!s) return 0;
	l = JS_GetPropertyStr(d->js, s->v, "length");
	if (JS_IsException(l)) throw_exc(d);
	JS_ToInt64(d->js, &n, l);
	JS_FreeValue(d->js, l);
	return n < 0 ? 0 : (duk_size_t) n;
}

duk_bool_t duk_strict_equals(duk_context *d, duk_idx_t a, duk_idx_t b)
{
	return JS_IsStrictEqual(d->js, at(d, a)->v, at(d, b)->v) ? 1 : 0;
}

duk_bool_t duk_opt_boolean(duk_context *d, duk_idx_t idx, duk_bool_t def)
{
	duk_slot *s = at_opt(d, idx);
	return !s || JS_IsUndefined(s->v) ? def : duk_get_boolean(d, idx);
}

duk_bool_t duk_require_boolean(duk_context *d, duk_idx_t idx)
{
	if (!duk_is_boolean(d, idx)) throw_type(d, "boolean required");
	return duk_get_boolean(d, idx);
}

duk_double_t duk_require_number(duk_context *d, duk_idx_t idx)
{
	if (!duk_is_number(d, idx)) throw_type(d, "number required");
	return duk_get_number(d, idx);
}

duk_int_t duk_require_int(duk_context *d, duk_idx_t idx)
{
	if (!duk_is_number(d, idx)) throw_type(d, "number required");
	return duk_get_int(d, idx);
}

const char *duk_require_lstring(duk_context *d, duk_idx_t idx, duk_size_t *len)
{
	if (!duk_is_string(d, idx)) throw_type(d, "string required");
	return duk_get_lstring(d, idx, len);
}
const char *duk_require_string(duk_context *d, duk_idx_t idx) { return duk_require_lstring(d, idx, NULL); }

/* ---- coerce ----------------------------------------------------------------- */

static void replace_value(duk_context *d, duk_slot *s, JSValue v)
{
	if (s->cs) {
		JS_FreeCString(d->js, s->cs);
		s->cs = NULL;
	}
	JS_FreeValue(d->js, s->v);
	s->v = v;
}

duk_bool_t duk_to_boolean(duk_context *d, duk_idx_t idx)
{
	duk_slot *s = at(d, idx);
	int r = JS_ToBool(d->js, s->v);
	if (r < 0) throw_exc(d);
	replace_value(d, s, JS_NewBool(d->js, r != 0));
	return r != 0;
}

duk_int_t duk_to_int(duk_context *d, duk_idx_t idx)
{
	duk_slot *s = at(d, idx);
	double r;
	int32_t i;
	if (JS_ToFloat64(d->js, &r, s->v) < 0) throw_exc(d);
	if (r != r) i = 0;
	else if (r >= 2147483647.0) i = 2147483647;
	else if (r <= -2147483648.0) i = (-2147483647 - 1);
	else i = (int32_t) r;
	replace_value(d, s, JS_NewInt32(d->js, i));
	return i;
}

duk_uint32_t duk_to_uint32(duk_context *d, duk_idx_t idx)
{
	duk_slot *s = at(d, idx);
	uint32_t u;
	if (JS_ToUint32(d->js, &u, s->v) < 0) throw_exc(d);
	replace_value(d, s, JS_NewUint32(d->js, u));
	return u;
}

duk_uint_t duk_to_uint(duk_context *d, duk_idx_t idx)
{
	duk_slot *s = at(d, idx);
	double r;
	duk_uint_t u;
	if (JS_ToFloat64(d->js, &r, s->v) < 0) throw_exc(d);
	u = (r != r || r <= 0) ? 0 : r >= 4294967295.0 ? 4294967295u : (duk_uint_t) r;
	replace_value(d, s, JS_NewUint32(d->js, u));
	return u;
}

const char *duk_to_lstring(duk_context *d, duk_idx_t idx, duk_size_t *len)
{
	duk_slot *s = at(d, idx);
	if (!JS_IsString(s->v)) {
		JSValue v = JS_ToString(d->js, s->v);
		if (JS_IsException(v)) throw_exc(d);
		replace_value(d, s, v);
	}
	return slot_cstring(d, s, len);
}
const char *duk_to_string(duk_context *d, duk_idx_t idx) { return duk_to_lstring(d, idx, NULL); }

const char *duk_safe_to_lstring(duk_context *d, duk_idx_t idx, duk_size_t *len)
{
	duk_slot *s = at(d, idx);
	if (!JS_IsString(s->v)) {
		JSValue v = JS_ToString(d->js, s->v);
		if (JS_IsException(v)) {
			JSValue e = JS_GetException(d->js);
			JS_FreeValue(d->js, e);
			v = JS_NewString(d->js, "[error]");
		}
		replace_value(d, s, v);
	}
	s->cs = JS_ToCStringLen(d->js, &s->cs_len, s->v);
	if (!s->cs) {
		JSValue e = JS_GetException(d->js);
		JS_FreeValue(d->js, e);
		replace_value(d, s, JS_NewString(d->js, "[error]"));
		s->cs = JS_ToCStringLen(d->js, &s->cs_len, s->v);
	}
	if (len) *len = s->cs ? s->cs_len : 0;
	return s->cs;
}
const char *duk_safe_to_string(duk_context *d, duk_idx_t idx) { return duk_safe_to_lstring(d, idx, NULL); }

const char *duk_safe_to_stacktrace(duk_context *d, duk_idx_t idx)
{
	duk_slot *s = at(d, idx);
	if (JS_IsObject(s->v)) {
		JSValue st = JS_GetPropertyStr(d->js, s->v, "stack");
		if (!JS_IsException(st) && JS_IsString(st)) {
			JSValue name = JS_GetPropertyStr(d->js, s->v, "name");
			JSValue msg = JS_GetPropertyStr(d->js, s->v, "message");
			const char *ns = JS_IsString(name) ? JS_ToCString(d->js, name) : NULL;
			const char *ms = JS_IsString(msg) ? JS_ToCString(d->js, msg) : NULL;
			const char *ss = JS_ToCString(d->js, st);
			char *joined = NULL;
			if (ss) {
				size_t n = strlen(ss) + (ns ? strlen(ns) : 0) + (ms ? strlen(ms) : 0) + 8;
				joined = malloc(n);
				if (joined) snprintf(joined, n, "%s%s%s\n%s", ns ? ns : "", ms ? ": " : "", ms ? ms : "", ss);
			}
			JSValue r = JS_NewString(d->js, joined ? joined : "[error]");
			free(joined);
			if (ns) JS_FreeCString(d->js, ns);
			if (ms) JS_FreeCString(d->js, ms);
			if (ss) JS_FreeCString(d->js, ss);
			JS_FreeValue(d->js, name);
			JS_FreeValue(d->js, msg);
			JS_FreeValue(d->js, st);
			replace_value(d, s, r);
			return duk_safe_to_string(d, idx);
		}
		if (JS_IsException(st)) {
			JSValue e = JS_GetException(d->js);
			JS_FreeValue(d->js, e);
		} else {
			JS_FreeValue(d->js, st);
		}
	}
	return duk_safe_to_string(d, idx);
}

void duk_concat(duk_context *d, duk_idx_t count)
{
	char *buf = NULL;
	size_t used = 0, cap = 0;
	JSValue r;
	duk_idx_t i;
	for (i = 0; i < count; i++) {
		size_t n;
		const char *p = duk_to_lstring(d, -count + i, &n);
		if (used + n + 1 > cap) {
			size_t nc = (used + n + 1) * 2;
			char *nb = realloc(buf, nc);
			if (!nb) { free(buf); JS_ThrowOutOfMemory(d->js); throw_exc(d); }
			buf = nb;
			cap = nc;
		}
		memcpy(buf + used, p, n);
		used += n;
	}
	r = JS_NewStringLen(d->js, buf ? buf : "", used);
	free(buf);
	if (JS_IsException(r)) throw_exc(d);
	duk_pop_n(d, count);
	push(d, r);
}

/* ---- properties ------------------------------------------------------------- */

static int hidden_key(const char *s) { return (unsigned char) s[0] == 0xFF; }

duk_bool_t duk_get_prop(duk_context *d, duk_idx_t obj)
{
	int o = absidx(d, obj);	/* the key is on top: resolve before popping */
	duk_slot *k = at(d, -1);
	struct duk_hthread *saved = d->heap->cur;
	JSAtom a;
	JSValue v;
	if (o < d->base || o >= d->top) throw_type(d, "invalid object index");
	a = JS_ValueToAtom(d->js, k->v);
	if (a == 0) throw_exc(d);
	d->heap->cur = d;
	v = JS_GetProperty(d->js, d->st[o].v, a);
	d->heap->cur = saved;
	JS_FreeAtom(d->js, a);
	if (JS_IsException(v)) throw_exc(d);
	{
		duk_bool_t found = !JS_IsUndefined(v);
		replace_value(d, &d->st[d->top - 1], v);
		return found;
	}
}

static duk_bool_t get_atom(duk_context *d, duk_idx_t obj, JSAtom a)
{
	struct duk_hthread *saved = d->heap->cur;
	JSValue v;
	duk_slot *o = at(d, obj);
	d->heap->cur = d;
	v = JS_GetProperty(d->js, o->v, a);
	d->heap->cur = saved;
	JS_FreeAtom(d->js, a);
	if (JS_IsException(v)) throw_exc(d);
	{
		duk_bool_t found = !JS_IsUndefined(v);
		push(d, v);
		return found;
	}
}

duk_bool_t duk_get_prop_string(duk_context *d, duk_idx_t obj, const char *key)
{
	return get_atom(d, obj, qa(d, key, strlen(key)));
}

duk_bool_t duk_get_prop_index(duk_context *d, duk_idx_t obj, duk_uarridx_t i)
{
	return get_atom(d, obj, JS_NewAtomUInt32(d->js, i));
}

/* Duktape looks the finalizer up through the prototype chain: the C code sets it on a
 * prototype (dukky: "Set the destructor") and every instance created from it is
 * finalised, with the instance as argument. QuickJS runs a finalizer only for the
 * object that dies, so the first numeric hidden property (the private pointer) an
 * instance receives gives it a sentinel of its own, copied from the inherited one;
 * later hidden numbers update the pairs the finalizer will be given. */
static char *hidden_name_to_key(const char *name, size_t len)
{
	char *k = malloc(len + 1);
	size_t a = 0, b = 0;
	if (!k) return NULL;
	while (b < len) {
		if (b + 2 < len && memcmp(name + b, HIDDEN_PREFIX, 3) == 0) {
			k[a++] = (char) 0xFF; b += 3;
		} else {
			k[a++] = name[b++];
		}
	}
	k[a] = 0;
	return k;
}

static void finalizer_note(duk_context *d, JSValue obj, JSAtom a, JSValue val)
{
	struct duk_heap *h = d->heap;
	JSAtom fa;
	JSValue inherited, sentinel;
	struct fin_job *t, *j = NULL;
	JSPropertyDescriptor desc;
	const char *name;
	size_t len;
	char *k;
	double v = 0;
	unsigned i;

	if (!JS_IsObject(obj) || !JS_IsNumber(val)) return;
	fa = qa(d, "\xFF\xFF" "finalizer", 11);
	inherited = JS_GetProperty(d->js, obj, fa);
	t = JS_IsObject(inherited) ? JS_GetOpaque(inherited, h->cls_fin) : NULL;
	if (t) {
		if (JS_GetOwnProperty(d->js, &desc, obj, fa) > 0) {
			/* own sentinel (set_finalizer on this object, or made here earlier) */
			j = JS_GetOpaque(desc.value, h->cls_fin);
			JS_FreeValue(d->js, desc.value);
			JS_FreeValue(d->js, desc.getter);
			JS_FreeValue(d->js, desc.setter);
		} else {
			j = calloc(1, sizeof(*j));
			if (j) {
				j->fn = t->fn;
				sentinel = JS_NewObjectClass(d->js, h->cls_fin);
				if (JS_IsException(sentinel)) {
					JS_FreeValue(d->js, JS_GetException(d->js));
					free(j);
					j = NULL;
				} else {
					JS_SetOpaque(sentinel, j);
					fin_register(h, j);
					JS_DefinePropertyValue(d->js, obj, fa, sentinel, JS_PROP_CONFIGURABLE);
				}
			}
		}
	}
	JS_FreeValue(d->js, inherited);
	JS_FreeAtom(d->js, fa);
	if (!j) return;
	name = JS_AtomToCStringLen(d->js, &len, a);
	if (!name) return;
	k = hidden_name_to_key(name, len);
	JS_FreeCString(d->js, name);
	if (!k) return;
	JS_ToFloat64(d->js, &v, val);
	for (i = 0; i < j->n; i++) {
		if (strcmp(j->kv[i].key, k) == 0) {
			j->kv[i].value = v;
			free(k);
			return;
		}
	}
	if (j->n < 4) {
		j->kv[j->n].key = k;
		j->kv[j->n].value = v;
		j->n++;
	} else {
		free(k);
	}
}

static duk_bool_t put_atom(duk_context *d, duk_idx_t obj, JSAtom a, int hidden)
{
	/* the value is on top */
	int o = absidx(d, obj);
	duk_slot *vs = at(d, -1);
	JSValue val = JS_DupValue(d->js, vs->v);
	struct duk_hthread *saved = d->heap->cur;
	int r;
	if (o < d->base || o >= d->top) throw_type(d, "invalid object index");
	d->heap->cur = d;
	if (hidden)
		r = JS_DefinePropertyValue(d->js, d->st[o].v, a, val, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
	else
		r = JS_SetProperty(d->js, d->st[o].v, a, val);
	if (r > 0 && hidden) finalizer_note(d, d->st[o].v, a, vs->v);
	d->heap->cur = saved;
	JS_FreeAtom(d->js, a);
	if (r < 0) throw_exc(d);
	duk_pop(d);
	return r > 0;
}

duk_bool_t duk_put_prop_string(duk_context *d, duk_idx_t obj, const char *key)
{
	int hidden = hidden_key(key);
	/* obj may be relative to the top: resolve before the value is popped */
	if (obj < 0) obj = duk_normalize_index(d, obj) ;
	return put_atom(d, obj, qa(d, key, strlen(key)), hidden);
}

duk_bool_t duk_put_prop_index(duk_context *d, duk_idx_t obj, duk_uarridx_t i)
{
	if (obj < 0) obj = duk_normalize_index(d, obj);
	return put_atom(d, obj, JS_NewAtomUInt32(d->js, i), 0);
}

duk_bool_t duk_put_prop(duk_context *d, duk_idx_t obj)
{
	/* stack: ... obj ... key value */
	int o = absidx(d, obj);
	duk_slot *ks = at(d, -2);
	JSAtom a;
	int hidden = 0;
	if (o < d->base || o >= d->top - 2) throw_type(d, "invalid object index");
	a = JS_ValueToAtom(d->js, ks->v);
	if (a == 0) throw_exc(d);
	if (JS_IsString(ks->v)) {
		const char *c = JS_ToCString(d->js, ks->v);
		if (c) {
			hidden = memcmp(c, HIDDEN_PREFIX, 3) == 0;
			JS_FreeCString(d->js, c);
		}
	}
	{
		JSValue val = JS_DupValue(d->js, d->st[d->top - 1].v);
		struct duk_hthread *saved = d->heap->cur;
		int r;
		d->heap->cur = d;
		if (hidden)
			r = JS_DefinePropertyValue(d->js, d->st[o].v, a, val, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
		else
			r = JS_SetProperty(d->js, d->st[o].v, a, val);
		if (r > 0 && hidden) finalizer_note(d, d->st[o].v, a, d->st[d->top - 1].v);
		d->heap->cur = saved;
		JS_FreeAtom(d->js, a);
		if (r < 0) throw_exc(d);
		duk_pop_2(d);
		return r > 0;
	}
}

static duk_bool_t del_atom(duk_context *d, int o, JSAtom a)
{
	int r = JS_DeleteProperty(d->js, d->st[o].v, a, 0);
	JS_FreeAtom(d->js, a);
	if (r < 0) throw_exc(d);
	return r > 0;
}

duk_bool_t duk_del_prop(duk_context *d, duk_idx_t obj)
{
	int o = absidx(d, obj);
	JSAtom a;
	if (o < d->base || o >= d->top - 1) throw_type(d, "invalid object index");
	a = JS_ValueToAtom(d->js, at(d, -1)->v);
	if (a == 0) throw_exc(d);
	{
		duk_bool_t r = del_atom(d, o, a);
		duk_pop(d);
		return r;
	}
}

duk_bool_t duk_del_prop_string(duk_context *d, duk_idx_t obj, const char *key)
{
	return del_atom(d, absidx(d, obj), qa(d, key, strlen(key)));
}

duk_bool_t duk_del_prop_index(duk_context *d, duk_idx_t obj, duk_uarridx_t i)
{
	return del_atom(d, absidx(d, obj), JS_NewAtomUInt32(d->js, i));
}

duk_bool_t duk_has_prop(duk_context *d, duk_idx_t obj)
{
	int o = absidx(d, obj);
	JSAtom a;
	int r;
	if (o < d->base || o >= d->top - 1) throw_type(d, "invalid object index");
	a = JS_ValueToAtom(d->js, at(d, -1)->v);
	if (a == 0) throw_exc(d);
	r = JS_HasProperty(d->js, d->st[o].v, a);
	JS_FreeAtom(d->js, a);
	if (r < 0) throw_exc(d);
	duk_pop(d);
	return r > 0;
}

duk_bool_t duk_get_global_string(duk_context *d, const char *key)
{
	duk_bool_t r;
	duk_push_global_object(d);
	r = duk_get_prop_string(d, -1, key);
	duk_remove(d, -2);
	return r;
}

duk_bool_t duk_put_global_string(duk_context *d, const char *key)
{
	duk_bool_t r;
	duk_push_global_object(d);
	duk_insert(d, -2);
	r = duk_put_prop_string(d, -2, key);
	duk_pop(d);
	return r;
}

void duk_def_prop(duk_context *d, duk_idx_t obj, duk_uint_t flags)
{
	int o = absidx(d, obj), n, first;
	JSValue key, val = JS_UNDEFINED, get = JS_UNDEFINED, set = JS_UNDEFINED;
	int f = 0;
	JSAtom a;
	int r;
	/* stack: key [value] [getter] [setter] */
	n = ((flags & DUK_DEFPROP_HAVE_VALUE) ? 1 : 0) + ((flags & DUK_DEFPROP_HAVE_GETTER) ? 1 : 0) +
			((flags & DUK_DEFPROP_HAVE_SETTER) ? 1 : 0);
	first = d->top - n - 1;
	if (o < d->base || first < d->base) throw_type(d, "bad defineProperty arguments");
	key = d->st[first].v;
	{
		int i = first + 1;
		if (flags & DUK_DEFPROP_HAVE_VALUE) val = d->st[i++].v;
		if (flags & DUK_DEFPROP_HAVE_GETTER) get = d->st[i++].v;
		if (flags & DUK_DEFPROP_HAVE_SETTER) set = d->st[i++].v;
	}
	if (flags & DUK_DEFPROP_HAVE_WRITABLE) f |= JS_PROP_HAS_WRITABLE | ((flags & DUK_DEFPROP_WRITABLE) ? JS_PROP_WRITABLE : 0);
	if (flags & DUK_DEFPROP_HAVE_ENUMERABLE) f |= JS_PROP_HAS_ENUMERABLE | ((flags & DUK_DEFPROP_ENUMERABLE) ? JS_PROP_ENUMERABLE : 0);
	/* NetSurf's generated bindings define their methods and attributes without
	 * DUK_DEFPROP_CONFIGURABLE; WebIDL (section 3.7.6, 3.7.7) makes operations
	 * and attributes configurable, and the web prelude patches some, so every
	 * definition from C code is configurable here. */
	f |= JS_PROP_HAS_CONFIGURABLE | JS_PROP_CONFIGURABLE;
	if (flags & DUK_DEFPROP_HAVE_VALUE) f |= JS_PROP_HAS_VALUE;
	if (flags & DUK_DEFPROP_HAVE_GETTER) f |= JS_PROP_HAS_GET;
	if (flags & DUK_DEFPROP_HAVE_SETTER) f |= JS_PROP_HAS_SET;
	a = JS_ValueToAtom(d->js, key);
	if (a == 0) throw_exc(d);
	r = JS_DefineProperty(d->js, d->st[o].v, a, val, get, set, f | JS_PROP_THROW);
	JS_FreeAtom(d->js, a);
	if (r < 0) throw_exc(d);
	duk_pop_n(d, n + 1);
}

void duk_get_prototype(duk_context *d, duk_idx_t idx)
{
	JSValue p = JS_GetPrototype(d->js, at(d, idx)->v);
	if (JS_IsException(p)) throw_exc(d);
	push(d, p);
}

void duk_set_prototype(duk_context *d, duk_idx_t idx)
{
	/* the prototype is on top */
	int o = absidx(d, idx);
	int r;
	if (o < d->base || o >= d->top - 1) throw_type(d, "invalid object index");
	r = JS_SetPrototype(d->js, d->st[o].v, d->st[d->top - 1].v);
	if (r < 0) throw_exc(d);
	duk_pop(d);
}

/* Finalizer: the object gets a hidden sentinel holding the C function and the
 * numeric hidden properties (the private pointers) it has now. */
void duk_set_finalizer(duk_context *d, duk_idx_t idx)
{
	/* stack: ... obj ... finalizer-function */
	int o = absidx(d, idx);
	struct duk_heap *h = d->heap;
	JSValue fnv, sentinel;
	struct fin_job *j;
	JSPropertyEnum *tab = NULL;
	uint32_t n = 0, i;
	JSAtom key;

	if (o < d->base || o >= d->top - 1) throw_type(d, "invalid object index");
	fnv = d->st[d->top - 1].v;
	j = calloc(1, sizeof(*j));
	if (!j) { JS_ThrowOutOfMemory(d->js); throw_exc(d); }
	/* ask the trampoline for its C function: a call with the probe as this */
	{
		JSValue probe = JS_NewObject(d->js), r;
		h->probe = JS_VALUE_GET_PTR(probe);
		h->probe_fn = NULL;
		r = JS_Call(d->js, fnv, probe, 0, NULL);
		JS_FreeValue(d->js, r);
		h->probe = NULL;
		JS_FreeValue(d->js, probe);
		j->fn = h->probe_fn;
	}
	if (!j->fn) { free(j); throw_type(d, "not a native function"); }
	if (JS_GetOwnPropertyNames(d->js, &tab, &n, d->st[o].v, JS_GPN_STRING_MASK) == 0) {
		for (i = 0; i < n && j->n < 4; i++) {
			JSPropertyDescriptor desc;
			size_t len;
			const char *name = JS_AtomToCStringLen(d->js, &len, tab[i].atom);
			if (name && len >= 3 && memcmp(name, HIDDEN_PREFIX, 3) == 0 &&
					JS_GetOwnProperty(d->js, &desc, d->st[o].v, tab[i].atom) > 0) {
				if (JS_IsNumber(desc.value)) {
					double v = 0;
					char *k = malloc(len + 1);
					JS_ToFloat64(d->js, &v, desc.value);
					if (k) {
						/* back to the 0xFF form the C code uses */
						size_t a = 0, b = 0;
						while (b < len) {
							if (b + 2 < len + 0 && memcmp(name + b, HIDDEN_PREFIX, 3) == 0) {
								k[a++] = (char) 0xFF; b += 3;
							} else {
								k[a++] = name[b++];
							}
						}
						k[a] = 0;
						j->kv[j->n].key = k;
						j->kv[j->n].value = v;
						j->n++;
					}
				}
				JS_FreeValue(d->js, desc.value);
				JS_FreeValue(d->js, desc.getter);
				JS_FreeValue(d->js, desc.setter);
			}
			if (name) JS_FreeCString(d->js, name);
		}
		JS_FreePropertyEnum(d->js, tab, n);
	}
	sentinel = JS_NewObjectClass(d->js, h->cls_fin);
	if (JS_IsException(sentinel)) {
		unsigned k;
		for (k = 0; k < j->n; k++) free(j->kv[k].key);
		free(j);
		throw_exc(d);
	}
	JS_SetOpaque(sentinel, j);
	fin_register(h, j);
	key = qa(d, "\xFF\xFF" "finalizer", 11);
	JS_DefinePropertyValue(d->js, d->st[o].v, key, sentinel, JS_PROP_CONFIGURABLE);
	JS_FreeAtom(d->js, key);
	duk_pop(d);
}

/* ---- calls and compilation ---------------------------------------------------- */

static duk_int_t do_call(duk_context *d, duk_idx_t nargs, int method)
{
	/* stack: func [this] args */
	int first = d->top - nargs - (method ? 2 : 1);
	JSValue fn, thisv, r, *argv;
	struct duk_hthread *saved = d->heap->cur;
	int i;
	if (first < d->base) throw_type(d, "call: bad stack");
	fn = d->st[first].v;
	thisv = method ? d->st[first + 1].v : JS_UNDEFINED;
	argv = nargs ? malloc((size_t) nargs * sizeof(*argv)) : NULL;
	if (nargs && !argv) { JS_ThrowOutOfMemory(d->js); return -1; }
	for (i = 0; i < nargs; i++) argv[i] = d->st[first + (method ? 2 : 1) + i].v;
	d->heap->cur = d;
	r = JS_Call(d->js, fn, thisv, nargs, argv);
	d->heap->cur = saved;
	free(argv);
	if (JS_IsException(r)) return -1;
	unwind(d, first);
	push(d, r);
	return 0;
}

void duk_call(duk_context *d, duk_idx_t nargs)
{
	if (do_call(d, nargs, 0) < 0) throw_exc(d);
}

static duk_int_t protected_call(duk_context *d, duk_idx_t nargs, int method)
{
	int first = d->top - nargs - (method ? 2 : 1);
	duk_catch c;
	duk_catch *prev = d->catch;
	struct duk_hthread *saved = d->heap->cur;
	int base = d->base;
	volatile int fv = first;
	if (first < d->base) throw_type(d, "call: bad stack");
	c.prev = prev;
	c.saved_cur = saved;
	d->catch = &c;
	if (setjmp(c.jb) != 0) {
		JSValue e = d->err;
		d->err = JS_UNDEFINED;
		d->catch = prev;
		d->heap->cur = saved;
		d->base = base;
		unwind(d, fv);
		push(d, e);
		return DUK_EXEC_ERROR;
	}
	if (do_call(d, nargs, method) < 0) {
		JSValue e = JS_GetException(d->js);
		d->catch = prev;
		unwind(d, fv);
		push(d, e);
		return DUK_EXEC_ERROR;
	}
	d->catch = prev;
	if (prev == NULL) {
		duk_qjs_run_jobs(d);
	}
	return DUK_EXEC_SUCCESS;
}

duk_int_t duk_pcall(duk_context *d, duk_idx_t nargs) { return protected_call(d, nargs, 0); }
duk_int_t duk_pcall_method(duk_context *d, duk_idx_t nargs) { return protected_call(d, nargs, 1); }

duk_int_t duk_safe_call(duk_context *d, duk_safe_call_function func, void *udata,
		duk_idx_t nargs, duk_idx_t nrets)
{
	int frame = d->top - nargs;
	int saved_base = d->base;
	duk_catch c;
	duk_catch *prev = d->catch;
	struct duk_hthread *saved = d->heap->cur;
	volatile int fv = frame;
	duk_ret_t rc;
	if (frame < d->base) throw_type(d, "safe_call: bad stack");
	c.prev = prev;
	c.saved_cur = saved;
	d->catch = &c;
	if (setjmp(c.jb) != 0) {
		JSValue e = d->err;
		duk_idx_t i;
		d->err = JS_UNDEFINED;
		d->catch = prev;
		d->heap->cur = saved;
		unwind(d, fv);
		d->base = saved_base;
		push(d, e);
		for (i = 1; i < nrets; i++) push(d, JS_UNDEFINED);
		return DUK_EXEC_ERROR;
	}
	d->base = frame;
	rc = func(d, udata);
	/* keep the top rc values, then pad or trim to nrets */
	{
		int keep = rc < 0 ? 0 : rc;
		int avail = d->top - frame;
		int i;
		duk_slot saved_slots[8];
		int ns = nrets < 8 ? nrets : 8;
		if (keep > avail) keep = avail;
		if (keep > ns) keep = ns;
		/* move the kept values out, free the rest */
		for (i = 0; i < keep; i++) saved_slots[i] = d->st[d->top - keep + i];
		d->top -= keep;
		unwind(d, frame);
		for (i = 0; i < keep; i++) { grow(d, 1); d->st[d->top++] = saved_slots[i]; }
		for (i = keep; i < nrets; i++) push(d, JS_UNDEFINED);
	}
	d->catch = prev;
	d->base = saved_base;
	return DUK_EXEC_SUCCESS;
}

static JSValue run_compiled(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv,
		int magic, JSValueConst *func_data)
{
	(void) this_val; (void) argc; (void) argv; (void) magic;
	return JS_EvalFunction(ctx, JS_DupValue(ctx, func_data[0]));
}

static duk_int_t compile(duk_context *d, duk_uint_t flags, const char *src, duk_size_t len, const char *fname)
{
	char *buf;
	JSValue code, fn;
	size_t n = len;
	size_t lead = 0;

	if (flags & DUK_COMPILE_FUNCTION) {
		/* the source is a function expression as NetSurf's event handlers
		 * pass it ("function (event) {...}"), or a function body */
		const char *p = src;
		size_t left = len;
		while (left && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) { p++; left--; }
		if (left >= 8 && memcmp(p, "function", 8) == 0) {
			buf = malloc(len + 4);
			if (!buf) { JS_ThrowOutOfMemory(d->js); return -1; }
			memcpy(buf, "(", 1); lead = 1;
			memcpy(buf + 1, src, len);
			memcpy(buf + 1 + len, "\n)", 2);
			n = len + 3;
		} else {
			buf = malloc(len + 32);
			if (!buf) { JS_ThrowOutOfMemory(d->js); return -1; }
			memcpy(buf, "(function(){", 12);
			memcpy(buf + 12, src, len);
			memcpy(buf + 12 + len, "\n})", 3);
			n = len + 15;
		}
		buf[n] = 0;
	} else {
		buf = malloc(len + 1);
		if (!buf) { JS_ThrowOutOfMemory(d->js); return -1; }
		memcpy(buf, src, len);
		buf[len] = 0;
	}
	(void) lead;
	code = JS_Eval(d->js, buf, n, fname ? fname : "eval", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY |
			((flags & DUK_COMPILE_STRICT) ? JS_EVAL_FLAG_STRICT : 0));
	free(buf);
	if (JS_IsException(code)) return -1;
	if (flags & DUK_COMPILE_FUNCTION) {
		fn = JS_EvalFunction(d->js, code);	/* the function itself */
		if (JS_IsException(fn)) return -1;
	} else {
		JSValue data[1];
		data[0] = code;
		fn = JS_NewCFunctionData(d->js, run_compiled, 0, 0, 1, data);
		JS_FreeValue(d->js, code);
		if (JS_IsException(fn)) return -1;
	}
	push(d, fn);
	return 0;
}

duk_int_t duk_pcompile_lstring_filename(duk_context *d, duk_uint_t flags, const char *src, duk_size_t len)
{
	/* stack: ... filename */
	duk_size_t flen;
	const char *fname = duk_to_lstring(d, -1, &flen);
	char name[128];
	duk_int_t r;
	snprintf(name, sizeof(name), "%.*s", (int) (flen < sizeof(name) - 1 ? flen : sizeof(name) - 1), fname);
	duk_pop(d);
	r = compile(d, flags, src, len, name);
	if (r < 0) {
		push(d, JS_GetException(d->js));
		return DUK_EXEC_ERROR;
	}
	return DUK_EXEC_SUCCESS;
}

duk_int_t duk_pcompile(duk_context *d, duk_uint_t flags)
{
	/* stack: ... source filename */
	duk_size_t slen, flen;
	const char *src, *fname;
	char name[128];
	char *copy;
	duk_int_t r;
	src = duk_to_lstring(d, -2, &slen);
	fname = duk_to_lstring(d, -1, &flen);
	snprintf(name, sizeof(name), "%.*s", (int) (flen < sizeof(name) - 1 ? flen : sizeof(name) - 1), fname);
	copy = malloc(slen + 1);
	if (!copy) { JS_ThrowOutOfMemory(d->js); push(d, JS_GetException(d->js)); return DUK_EXEC_ERROR; }
	memcpy(copy, src, slen);
	duk_pop_2(d);
	r = compile(d, flags, copy, slen, name);
	free(copy);
	if (r < 0) {
		push(d, JS_GetException(d->js));
		return DUK_EXEC_ERROR;
	}
	return DUK_EXEC_SUCCESS;
}

/* ---- jobs and modules ----------------------------------------------------------- */

int duk_qjs_run_jobs(duk_context *d)
{
	struct duk_heap *h = d->heap;
	int count = 0;
	JSContext *c;
	struct duk_hthread *saved = h->cur;
	/* QuickJS does not say which context a job belongs to before it runs it;
	 * the jobs of a script are run by the thread that ran the script. */
	h->cur = d;
	for (;;) {
		int r = JS_ExecutePendingJob(h->rt, &c);
		if (r <= 0) {
			if (r < 0) {
				JSValue e = JS_GetException(c);
				JS_FreeValue(c, e);
			}
			break;
		}
		count++;
		if (count > 100000) break;
	}
	h->cur = saved;
	reap_threads(h);
	run_finalizers(h);
	return count;
}

duk_int_t duk_qjs_eval_module(duk_context *d, const char *src, duk_size_t len, const char *filename)
{
	char *buf = malloc(len + 1);
	JSValue r;
	if (!buf) { JS_ThrowOutOfMemory(d->js); push(d, JS_GetException(d->js)); return DUK_EXEC_ERROR; }
	memcpy(buf, src, len);
	buf[len] = 0;
	d->heap->cur = d;
	r = JS_Eval(d->js, buf, len, filename, JS_EVAL_TYPE_MODULE);
	free(buf);
	if (JS_IsException(r)) {
		push(d, JS_GetException(d->js));
		return DUK_EXEC_ERROR;
	}
	push(d, r);
	return DUK_EXEC_SUCCESS;
}

duk_int_t duk_qjs_compile_module(duk_context *d, const char *src, duk_size_t len, const char *filename)
{
	char *buf = malloc(len + 1);
	JSValue r;
	if (!buf) { JS_ThrowOutOfMemory(d->js); push(d, JS_GetException(d->js)); return DUK_EXEC_ERROR; }
	memcpy(buf, src, len);
	buf[len] = 0;
	r = JS_Eval(d->js, buf, len, filename, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
	free(buf);
	if (JS_IsException(r)) {
		push(d, JS_GetException(d->js));
		return DUK_EXEC_ERROR;
	}
	JS_FreeValue(d->js, r);
	return DUK_EXEC_SUCCESS;
}
