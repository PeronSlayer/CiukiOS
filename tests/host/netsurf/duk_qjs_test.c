/* fx-browser2-js: the Duktape API over QuickJS-ng (sdk/netsurf/port/duk_qjs.c)
 * and the ES2022/2023 language level of the engine. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdk/netsurf/port/duk_qjs.h"

static void *a_alloc(void *u, duk_size_t n) { (void) u; return malloc(n); }
static void *a_realloc(void *u, void *p, duk_size_t n) { (void) u; return realloc(p, n); }
static void a_free(void *u, void *p) { (void) u; free(p); }
duk_bool_t dukky_check_timeout(void *udata) { (void) udata; return 0; }

static unsigned finalised;
static duk_ret_t fin_fn(duk_context *c)
{
	void *p;
	duk_get_prop_string(c, 0, "\xff\xffpriv");
	p = duk_get_pointer(c, -1);
	if (!p) return 0;		/* a prototype has no private data, as in dukky's destructors */
	assert(p == (void *) 0x1234);
	finalised++;
	return 0;
}
static duk_ret_t add_fn(duk_context *c)
{
	duk_push_int(c, duk_get_int(c, 0) + duk_get_int(c, 1));
	return 1;
}
static duk_ret_t this_name(duk_context *c)
{
	duk_push_this(c);
	duk_get_prop_string(c, -1, "name");
	return 1;
}
static duk_ret_t boom(duk_context *c) { duk_error(c, DUK_ERR_TYPE_ERROR, "boom %d", 7); }
static duk_ret_t safe_inner(duk_context *c, void *u)
{
	(void) u;
	duk_push_string(c, "x");
	duk_push_string(c, "y");
	duk_concat(c, 2);
	return 1;
}
static duk_ret_t safe_throw(duk_context *c, void *u) { (void) u; duk_get_prop_string(c, -1, "x"); return 0; }

static int eval(duk_context *c, const char *src)
{
	duk_push_string(c, "test.js");
	if (duk_pcompile_lstring_filename(c, DUK_COMPILE_EVAL, src, strlen(src)) != 0) return -1;
	return duk_pcall(c, 0);
}

static void expect_str(duk_context *c, const char *src, const char *want);
static void expect_blk(duk_context *c, const char *src, const char *want)
{
	char buf[1024];
	snprintf(buf, sizeof(buf), "{ %s }", src);
	expect_str(c, buf, want);
}

static void expect_str(duk_context *c, const char *src, const char *want)
{
	int top = duk_get_top(c);
	int r = eval(c, src);
	const char *got = duk_safe_to_string(c, -1);
	if (r != 0 || strcmp(got, want) != 0) {
		fprintf(stderr, "FAIL: %s\n  want %s\n  got  %s (r=%d)\n", src, want, got, r);
		exit(1);
	}
	duk_set_top(c, top);
}

int main(void)
{
	duk_context *ctx = duk_create_heap(a_alloc, a_realloc, a_free, NULL, NULL);
	duk_context *th;
	assert(ctx);

	/* stack discipline */
	duk_push_int(ctx, 1); duk_push_int(ctx, 2); duk_push_int(ctx, 3);
	duk_insert(ctx, 0);
	assert(duk_get_int(ctx, 0) == 3 && duk_get_int(ctx, 1) == 1 && duk_get_int(ctx, -1) == 2);
	duk_remove(ctx, 1);
	duk_replace(ctx, 0);
	assert(duk_get_top(ctx) == 1 && duk_get_int(ctx, 0) == 2);
	duk_pop(ctx);
	assert(duk_get_top(ctx) == 0);

	/* native functions, this, errors */
	duk_push_global_object(ctx);
	duk_push_c_function(ctx, add_fn, 2);
	duk_put_prop_string(ctx, -2, "add");
	duk_push_c_function(ctx, this_name, 0);
	duk_put_prop_string(ctx, -2, "thisName");
	duk_push_c_function(ctx, boom, DUK_VARARGS);
	duk_put_prop_string(ctx, -2, "boom");
	duk_pop(ctx);
	expect_str(ctx, "String(add(40, 2))", "42");
	expect_str(ctx, "String(add(1))", "1"); /* a missing argument is undefined: duk_get_int gives 0 */
	expect_str(ctx, "var o = {name: 'n', f: thisName}; o.f()", "n");
	expect_str(ctx, "try { boom() } catch (e) { e.name + ':' + e.message }", "TypeError:boom 7");

	/* safe_call: result and error */
	duk_push_int(ctx, 0);
	assert(duk_safe_call(ctx, safe_inner, NULL, 0, 1) == DUK_EXEC_SUCCESS);
	assert(strcmp(duk_get_string(ctx, -1), "xy") == 0);
	duk_pop_2(ctx);
	duk_push_undefined(ctx);
	assert(duk_safe_call(ctx, safe_throw, NULL, 1, 1) == DUK_EXEC_ERROR);
	assert(duk_get_type(ctx, -1) == DUK_TYPE_OBJECT);
	duk_pop(ctx);
	assert(duk_get_top(ctx) == 0);

	/* hidden properties are not enumerable; keys with 0xFF bytes round trip */
	duk_push_object(ctx);
	duk_push_int(ctx, 5);
	duk_put_prop_string(ctx, -2, "\xff\xffsecret");
	duk_push_int(ctx, 6);
	duk_put_prop_string(ctx, -2, "shown");
	duk_get_prop_string(ctx, -1, "\xff\xffsecret");
	assert(duk_get_int(ctx, -1) == 5);
	duk_pop(ctx);
	duk_put_global_string(ctx, "hid");
	expect_str(ctx, "Object.keys(hid).join()", "shown");

	/* pointers as keys and values, threads with their own global */
	duk_push_pointer(ctx, (void *) 0x1234);
	assert(duk_get_pointer(ctx, -1) == (void *) 0x1234);
	duk_pop(ctx);
	duk_push_string(ctx, "shared");
	duk_put_global_string(ctx, "\xff\xffprotos");
	duk_push_thread(ctx);
	th = duk_require_context(ctx, -1);
	duk_get_global_string(th, "\xff\xffprotos");	/* the creator's global until replaced */
	assert(strcmp(duk_get_string(th, -1), "shared") == 0);
	duk_pop(th);
	duk_push_object(th);
	duk_push_string(th, "win");
	duk_put_prop_string(th, -2, "title");
	duk_set_global_object(th);
	expect_str(th, "title + typeof Array", "winfunction");
	expect_str(th, "'\\u00e9'.length + ',' + '\\u20ac'.length", "1,1"); /* escapes in a window thread */
	expect_str(th, "typeof add", "undefined"); /* the main global's names are not shared */
	duk_pop(ctx);

	/* finalizer: queued when the object dies, run by duk_gc */
	duk_push_object(ctx);
	duk_push_pointer(ctx, (void *) 0x1234);
	duk_put_prop_string(ctx, -2, "\xff\xffpriv");
	duk_dup(ctx, -1);
	duk_push_c_function(ctx, fin_fn, 1);
	duk_set_finalizer(ctx, -2);
	duk_pop(ctx);
	assert(finalised == 0);
	duk_pop(ctx);
	duk_gc(ctx, 0);
	assert(finalised == 1);

	/* ES2022/2023 language level (the site's bundle uses these) */
	expect_blk(ctx, "const o = {a: {b: 5}}; String(o?.a?.b) + String(o.x?.y) + (null \?\? 'd')", "5undefinedd");
	expect_blk(ctx, "let x = null; x \?\?= 3; let y = 0; y ||= 4; let z = 1; z &&= 9; [x, y, z].join()", "3,4,9");
	expect_blk(ctx, "class A { #p = 2; static s = 3; get p() { return this.#p } static { A.t = 4 } } new A().p + A.s + A.t + ''", "9");
	expect_blk(ctx, "const [a, ...r] = [1, 2, 3]; const {q, ...rest} = {q: 1, w: 2, e: 3}; r.length + Object.keys(rest).join('')", "2we");
	expect_blk(ctx, "[1, 2, 3].at(-1) + ',' + 'abc'.at(-1) + ',' + Object.hasOwn({k: 1}, 'k')", "3,c,true");
	expect_blk(ctx, "`a${1 + 1}b`.replaceAll('b', 'c')", "a2c");
	expect_blk(ctx, "[3, 1, 2].toSorted().join() + [1, 2, 3].findLast(x => x < 3) + [1, 2, 3].with(0, 9).join('')", "1,2,32923");
	expect_blk(ctx, "(async () => 1)() instanceof Promise ? 'p' : 'n'", "p");
	expect_blk(ctx, "BigInt(2) ** 70n + ''", "1180591620717411303424");
	expect_blk(ctx, "new Date(0).toISOString() + (0.1 + 0.2).toFixed(2) + parseFloat('1e3') + Math.round(2.5)", "1970-01-01T00:00:00.000Z0.301000" "3");
	expect_blk(ctx, "JSON.stringify({a: [1, {b: 2}], c: 'x'}) + [...'ab'].length + /(?<y>\\d{4})-(\\d\\d)/u.exec('2026-11').groups.y", "{\"a\":[1,{\"b\":2}],\"c\":\"x\"}22026");

	/* non-ASCII text: escapes, literals and strings pushed from C keep one character per code point */
	expect_blk(ctx, "'\\u00e9'.length + ',' + '\\u20ac'.length + ',' + '\\u00e9'.charCodeAt(0)", "1,1,233");
	expect_blk(ctx, "'\xc3\xa9'.length + ',' + '\xc3\xa9'.charCodeAt(0)", "1,233");
	/* numbers: the x87-only i686 target (-march=pentiumpro -mno-sse -mno-sse2) must give the
	 * IEEE double results of the language (ECMA-262 6.1.6.1, 7.1.12 Number::toString) */
	expect_blk(ctx, "String(0.1 + 0.2) + ',' + (0.1 + 0.2).toFixed(20) + ',' + 1e21 + ',' + 123456789 * 987654321", "0.30000000000000004,0.30000000000000004441,1e+21,121932631112635260");
	expect_blk(ctx, "String(2 ** 53 + 1) + ',' + (9007199254740993 === 9007199254740992) + ',' + Math.fround(5.55) + ',' + Math.round(-0.5)", "9007199254740992,true,5.550000190734863,0");
	expect_blk(ctx, "parseFloat('1.7976931348623157e308') + ',' + Number.MIN_VALUE + ',' + (5e-324 / 2) + ',' + (255).toString(16) + ',' + (0.5).toString(2)", "1.7976931348623157e+308,5e-324,0,ff,0.1");
	expect_blk(ctx, "[0.1 * 3, 4.35 * 100, 1.005 * 1000, 8.2 - 0.2, 1 / 3].join()", "0.30000000000000004,434.99999999999994,1004.9999999999999,7.999999999999999,0.3333333333333333");
	expect_blk(ctx, "String(Math.pow(2, 0.5)) + ',' + Math.sqrt(2) + ',' + Math.sin(1) + ',' + Math.exp(1) + ',' + Math.log(10)", "1.4142135623730951,1.4142135623730951,0.8414709848078965,2.718281828459045,2.302585092994046");
	expect_blk(ctx, "(1e300 * 1e10) + ',' + (-1e300 * 1e10) + ',' + (0 / 0) + ',' + (2 ** 1023 * 2) + ',' + (2 ** -1074) + ',' + (2 ** -1075)", "Infinity,-Infinity,NaN,Infinity,5e-324,0");
	/* Duktape finds the finalizer through the prototype chain: set on a prototype (as dukky's
	 * generated bindings do), it runs for every instance that dies, with the instance's private
	 * pointer, once per instance */
	{
		unsigned before = finalised;
		duk_push_object(ctx);			/* prototype */
		duk_dup(ctx, -1);
		duk_push_c_function(ctx, fin_fn, 1);
		duk_set_finalizer(ctx, -2);
		duk_pop(ctx);
		for (int k = 0; k < 3; k++) {
			duk_push_object(ctx);			/* instance, the prototype stays below */
			duk_dup(ctx, -2);
			duk_set_prototype(ctx, -2);
			duk_push_pointer(ctx, (void *) 0x1234);
			duk_put_prop_string(ctx, -2, "\xff\xffpriv");
			duk_pop(ctx);
		}
		assert(finalised == before);
		duk_gc(ctx, 0);
		assert(finalised == before + 3);
		duk_pop(ctx);				/* the prototype itself: no private pointer, no finalizer call */
	}
	/* import maps (HTML "resolve a module specifier"): exact keys, trailing-slash prefixes (the longest wins), scopes (the longest
	 * matching scope first, falling back to the top level), relative and absolute URLs, a bare specifier without a mapping */
	{
		char *r;
		assert(duk_qjs_importmap_add(ctx, NULL, "lib", "http://h.example/m/a.js") == 0);
		assert(duk_qjs_importmap_add(ctx, NULL, "pkg/", "http://h.example/m/") == 0);
		assert(duk_qjs_importmap_add(ctx, NULL, "pkg/deep/", "http://h.example/n/") == 0);
		assert(duk_qjs_importmap_add(ctx, "http://h.example/scoped/", "alias", "http://h.example/b.js") == 0);
		assert(duk_qjs_importmap_add(ctx, "http://h.example/scoped/inner/", "alias", "http://h.example/c.js") == 0);
		assert(duk_qjs_importmap_add(ctx, NULL, "http://h.example/orig.js", "http://h.example/mapped.js") == 0);
		r = duk_qjs_module_resolve(ctx, "lib", "http://h.example/app/main.js");
		assert(r && !strcmp(r, "http://h.example/m/a.js")); free(r);
		r = duk_qjs_module_resolve(ctx, "pkg/x/y.js", "http://h.example/app/main.js");
		assert(r && !strcmp(r, "http://h.example/m/x/y.js")); free(r);
		r = duk_qjs_module_resolve(ctx, "pkg/deep/z.js", "http://h.example/app/main.js");
		assert(r && !strcmp(r, "http://h.example/n/z.js")); free(r);
		assert(duk_qjs_module_resolve(ctx, "alias", "http://h.example/app/main.js") == NULL);	/* outside the scope: bare, unmapped */
		r = duk_qjs_module_resolve(ctx, "alias", "http://h.example/scoped/z.js");
		assert(r && !strcmp(r, "http://h.example/b.js")); free(r);
		r = duk_qjs_module_resolve(ctx, "alias", "http://h.example/scoped/inner/z.js");
		assert(r && !strcmp(r, "http://h.example/c.js")); free(r);
		r = duk_qjs_module_resolve(ctx, "lib", "http://h.example/scoped/z.js");	/* the scope has no "lib": top level applies */
		assert(r && !strcmp(r, "http://h.example/m/a.js")); free(r);
		r = duk_qjs_module_resolve(ctx, "./rel.js", "http://h.example/app/main.js");
		assert(r && !strcmp(r, "http://h.example/app/rel.js")); free(r);
		r = duk_qjs_module_resolve(ctx, "../up.js", "http://h.example/app/sub/main.js");
		assert(r && !strcmp(r, "http://h.example/app/up.js")); free(r);
		r = duk_qjs_module_resolve(ctx, "http://h.example/orig.js", "http://h.example/app/main.js");	/* a URL key maps too */
		assert(r && !strcmp(r, "http://h.example/mapped.js")); free(r);
		assert(duk_qjs_module_resolve(ctx, "nothing", "http://h.example/app/main.js") == NULL);
		/* a bare static import is resolved through the map when the module graph is linked */
		{
			const char *top = "import {v} from 'lib'; globalThis.viaMap = v;", *mod = "export const v = 'mapped';";
			assert(duk_qjs_module_define(ctx, "http://h.example/m/a.js", mod, strlen(mod)) == 0);
			assert(duk_qjs_eval_module(ctx, top, strlen(top), "http://h.example/app/top.js") == DUK_EXEC_SUCCESS);
			duk_pop(ctx);
			expect_str(ctx, "globalThis.viaMap", "mapped");
		}
	}
	/* import(): the engine hands the resolved name to the page layer's handler (the global's hidden "ciukiDyn" function), which
	 * answers with duk_qjs_dynamic_finish after fetching the graph; the promise settles then */
	{
		const char *mod_dyn = "export const dyn = 'loaded';";
		assert(eval(ctx, "globalThis.__ids = []; globalThis.dynDone = ''; (function (id, name) { __ids.push(id + ':' + name); })") == 0);
		duk_push_global_object(ctx);			/* the handler is kept under the hidden key, as web.inc does */
		duk_dup(ctx, -2);
		duk_put_prop_string(ctx, -2, "\xff" "ciukiDyn");
		duk_pop_2(ctx);
		expect_str(ctx, "import('http://h.example/dyn.js').then(function (m) { dynDone = m.dyn; }, function (e) { dynDone = 'rejected:' + e.message; }); 0", "0");
		expect_str(ctx, "__ids.length", "1");
		expect_str(ctx, "__ids[0].replace(/^[0-9]+:/, '')", "http://h.example/dyn.js");
		duk_push_global_object(ctx);
		duk_get_prop_string(ctx, -1, "__ids");
		duk_get_prop_index(ctx, -1, 0);
		{
			int id = atoi(duk_safe_to_string(ctx, -1));
			assert(id > 0);
			duk_pop_n(ctx, 3);
			assert(duk_qjs_module_define(ctx, "http://h.example/dyn.js", mod_dyn, strlen(mod_dyn)) == 0);
			duk_qjs_dynamic_finish(ctx, id, 1, NULL);
		}
		expect_str(ctx, "0", "0");			/* the promise jobs run when this entry returns */
		expect_str(ctx, "dynDone", "loaded");
		/* a failed fetch rejects the import() promise with the message */
		expect_str(ctx, "__ids.length = 0; import('http://h.example/gone.js').then(function () { dynDone = 'resolved'; }, function (e) { dynDone = 'rejected:' + e.message; }); 0", "0");
		expect_str(ctx, "__ids.length", "1");
		duk_push_global_object(ctx);
		duk_get_prop_string(ctx, -1, "__ids");
		duk_get_prop_index(ctx, -1, 0);
		{
			int id = atoi(duk_safe_to_string(ctx, -1));
			duk_pop_n(ctx, 3);
			duk_qjs_dynamic_finish(ctx, id, 0, "no such module");
		}
		expect_str(ctx, "0", "0");			/* the promise jobs run when this entry returns */
		expect_str(ctx, "dynDone", "rejected:no such module");
		/* a bare specifier with no mapping rejects without asking the page layer */
		expect_str(ctx, "__ids.length = 0; import('nothing').then(function () { dynDone = 'resolved'; }, function (e) { dynDone = e.name; }); 0", "0");
		expect_str(ctx, "__ids.length", "0");
		expect_str(ctx, "0", "0");			/* the promise jobs run when this entry returns */
		expect_str(ctx, "dynDone", "TypeError");
	}
	/* module graph: the loader serves what duk_qjs_module_define registered, resolves "./", "../" and "/"
	 * against the importing URL, and reports what it lacks so the page layer can fetch it */
	{
		const char *dep = NULL;
		const char *mod_a = "import {b} from '../../b.js'; export const a = 40 + b;", *mod_b = "export const b = 2;", *mod_top = "globalThis.topRan = 1;";
		const char *entry = "import {a} from './lib/a.js'; import '/top.js'; globalThis.modResult = a + globalThis.topRan;";
		assert(duk_qjs_eval_module(ctx, entry, strlen(entry), "http://h.example/app/main.js") == DUK_EXEC_ERROR);
		duk_pop(ctx);
		assert(duk_qjs_module_missing(ctx, 0, &dep) >= 1);
		assert(!strcmp(dep, "http://h.example/app/lib/a.js"));
		assert(duk_qjs_module_define(ctx, "http://h.example/app/lib/a.js", mod_a, strlen(mod_a)) == 0);
		assert(duk_qjs_eval_module(ctx, entry, strlen(entry), "http://h.example/app/main.js") == DUK_EXEC_ERROR);
		duk_pop(ctx);
		assert(duk_qjs_module_missing(ctx, 0, &dep) >= 1);
		assert(!strcmp(dep, "http://h.example/b.js"));
		assert(duk_qjs_module_define(ctx, "http://h.example/b.js", mod_b, strlen(mod_b)) == 0);
		assert(duk_qjs_module_define(ctx, "http://h.example/top.js", mod_top, strlen(mod_top)) == 0);
		assert(duk_qjs_eval_module(ctx, entry, strlen(entry), "http://h.example/app/main.js") == DUK_EXEC_SUCCESS);
		duk_pop(ctx);
		assert(duk_qjs_module_missing(ctx, 0, &dep) == 0);
		expect_str(ctx, "globalThis.modResult", "43");
		/* the registry is bounded */
		{
			unsigned i, refused = 0;
			char name[64];
			for (i = 0; i < 200; i++) {
				snprintf(name, sizeof name, "http://h.example/m%u.js", i);
				if (duk_qjs_module_define(ctx, name, "export {};", 10)) refused++;
			}
			assert(refused > 0);
		}
	}
	/* Duktape finalises what is still alive when the heap is destroyed: an object held by a
	 * window's global (a DOM wrapper) runs its finalizer then, so its private data is released */
	{
		unsigned before = finalised;
		duk_context *win;
		duk_push_thread(ctx);
		win = duk_require_context(ctx, -1);
		duk_push_object(win);
		duk_set_global_object(win);
		duk_push_object(win);
		duk_push_pointer(win, (void *) 0x1234);
		duk_put_prop_string(win, -2, "\xff\xffpriv");
		duk_dup(win, -1);
		duk_push_c_function(win, fin_fn, 1);
		duk_set_finalizer(win, -2);
		duk_pop(win);
		duk_put_global_string(win, "doc");
		/* and one kept alive by the main context's global */
		duk_push_object(ctx);
		duk_push_pointer(ctx, (void *) 0x1234);
		duk_put_prop_string(ctx, -2, "\xff\xffpriv");
		duk_dup(ctx, -1);
		duk_push_c_function(ctx, fin_fn, 1);
		duk_set_finalizer(ctx, -2);
		duk_pop(ctx);
		duk_put_global_string(ctx, "keptbymain");
		assert(finalised == before);
		duk_destroy_heap(ctx);
		assert(finalised == before + 2);
	}
	printf("PASS duk_qjs: stack, native calls, errors, safe_call, hidden keys, threads, finalizers, ES2022 syntax, module graph, import maps, import()\n");
	return 0;
}
