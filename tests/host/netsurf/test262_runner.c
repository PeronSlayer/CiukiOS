/* fx-browser2-js: one test262 test on the vendored QuickJS-ng (third_party/quickjs-ng).
 *
 * The runner only embeds the engine (no quickjs-libc): print(), the $262 host object, a file module
 * loader and the job queue. The Python driver (test262_driver.py) reads the test metadata, picks the
 * harness files and interprets the result, so this program stays small.
 *
 *   test262_runner [--strict] [--module] [--async] [--pre file]... file
 *
 * Output: lines printed by the test, then exactly one of
 *   RESULT pass
 *   RESULT fail <phase> <ErrorName>: <message>      phase = parse | runtime
 *   RESULT noasync                                 --async test never printed Test262:AsyncTestComplete
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quickjs.h"

#pragma GCC diagnostic ignored "-Wunused-parameter"

static int async_done;
static int async_failed;

static JSValue js_print(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	for (int i = 0; i < argc; i++) {
		const char *s = JS_ToCString(ctx, argv[i]);
		if (!s)
			return JS_EXCEPTION;
		if (i)
			fputc(' ', stdout);
		fputs(s, stdout);
		if (strstr(s, "Test262:AsyncTestComplete"))
			async_done = 1;
		if (strstr(s, "Test262:AsyncTestFailure"))
			async_failed = 1;
		JS_FreeCString(ctx, s);
	}
	fputc('\n', stdout);
	return JS_UNDEFINED;
}

static char *read_file(const char *name, size_t *len)
{
	FILE *f = fopen(name, "rb");
	long n;
	char *buf;

	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	buf = malloc(n + 1);
	if (!buf || fread(buf, 1, n, f) != (size_t)n) {
		fclose(f);
		free(buf);
		return NULL;
	}
	fclose(f);
	buf[n] = 0;
	*len = n;
	return buf;
}

static void report_exception(JSContext *ctx, const char *phase, JSValue exc)
{
	const char *name = "Error", *msg = "";
	JSValue n = JS_UNDEFINED, m = JS_UNDEFINED;

	if (JS_IsObject(exc)) {
		n = JS_GetPropertyStr(ctx, exc, "name");
		m = JS_GetPropertyStr(ctx, exc, "message");
	}
	if (!JS_IsUndefined(n) && JS_IsString(n))
		name = JS_ToCString(ctx, n);
	if (!JS_IsUndefined(m) && JS_IsString(m))
		msg = JS_ToCString(ctx, m);
	else if (!JS_IsObject(exc)) {
		msg = JS_ToCString(ctx, exc);
		name = "Thrown";
	}
	printf("RESULT fail %s %s: %s\n", phase, name ? name : "Error", msg ? msg : "");
}

static JSModuleDef *load_module(JSContext *ctx, const char *name, void *opaque)
{
	size_t len;
	char *src = read_file(name, &len);
	JSValue fn;

	(void)opaque;
	if (!src) {
		JS_ThrowReferenceError(ctx, "could not load module '%s'", name);
		return NULL;
	}
	fn = JS_Eval(ctx, src, len, name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
	free(src);
	if (JS_IsException(fn))
		return NULL;
	{
		JSModuleDef *m = JS_VALUE_GET_PTR(fn);
		JS_FreeValue(ctx, fn);
		return m;
	}
}

static JSValue js_262_eval_script(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	size_t len;
	const char *s;
	JSValue r;

	if (argc < 1)
		return JS_UNDEFINED;
	s = JS_ToCStringLen(ctx, &len, argv[0]);
	if (!s)
		return JS_EXCEPTION;
	r = JS_Eval(ctx, s, len, "<evalScript>", JS_EVAL_TYPE_GLOBAL);
	JS_FreeCString(ctx, s);
	return r;
}

static JSValue js_262_gc(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	JS_RunGC(JS_GetRuntime(ctx));
	return JS_UNDEFINED;
}

static JSValue js_262_detach(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	if (argc >= 1)
		JS_DetachArrayBuffer(ctx, argv[0]);
	return JS_NULL;
}

static void install_host(JSContext *ctx);

static JSValue js_262_create_realm(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
	JSContext *c = JS_NewContext(JS_GetRuntime(ctx));
	JSValue g, o;

	if (!c)
		return JS_ThrowOutOfMemory(ctx);
	install_host(c);
	g = JS_GetGlobalObject(c);
	o = JS_GetPropertyStr(c, g, "$262");
	JS_FreeValue(c, g);
	/* The realm's $262 object belongs to its own context; keep the context alive through it. */
	return o;
}

static void install_host(JSContext *ctx)
{
	JSValue g = JS_GetGlobalObject(ctx), o = JS_NewObject(ctx);

	JS_SetPropertyStr(ctx, g, "print", JS_NewCFunction(ctx, js_print, "print", 1));
	JS_SetPropertyStr(ctx, o, "evalScript", JS_NewCFunction(ctx, js_262_eval_script, "evalScript", 1));
	JS_SetPropertyStr(ctx, o, "gc", JS_NewCFunction(ctx, js_262_gc, "gc", 0));
	JS_SetPropertyStr(ctx, o, "detachArrayBuffer", JS_NewCFunction(ctx, js_262_detach, "detachArrayBuffer", 1));
	JS_SetPropertyStr(ctx, o, "createRealm", JS_NewCFunction(ctx, js_262_create_realm, "createRealm", 0));
	JS_SetPropertyStr(ctx, o, "global", JS_DupValue(ctx, g));
	JS_SetPropertyStr(ctx, g, "$262", o);
	JS_FreeValue(ctx, g);
}

/* Run a global script or module; 1 on success. */
static int run_one(JSContext *ctx, const char *file, int module, int strict, int last)
{
	size_t len;
	char *src = read_file(file, &len);
	int flags = module ? JS_EVAL_TYPE_MODULE : JS_EVAL_TYPE_GLOBAL;
	JSValue fn, r;

	if (!src) {
		printf("RESULT fail parse Error: cannot read %s\n", file);
		return 0;
	}
	if (strict && !module)
		flags |= JS_EVAL_FLAG_STRICT;
	fn = JS_Eval(ctx, src, len, file, flags | JS_EVAL_FLAG_COMPILE_ONLY);
	free(src);
	if (JS_IsException(fn)) {
		JSValue e = JS_GetException(ctx);
		report_exception(ctx, "parse", e);
		JS_FreeValue(ctx, e);
		return 0;
	}
	r = JS_EvalFunction(ctx, fn);
	if (JS_IsException(r)) {
		JSValue e = JS_GetException(ctx);
		report_exception(ctx, "runtime", e);
		JS_FreeValue(ctx, e);
		return 0;
	}
	if (module) {
		/* Run the jobs until the evaluation promise settles; a rejection is a runtime error. */
		JSContext *c;
		while (JS_PromiseState(ctx, r) == JS_PROMISE_PENDING && JS_ExecutePendingJob(JS_GetRuntime(ctx), &c) > 0)
			;
		if (JS_PromiseState(ctx, r) == JS_PROMISE_REJECTED) {
			JSValue e = JS_PromiseResult(ctx, r);
			report_exception(ctx, "runtime", e);
			JS_FreeValue(ctx, e);
			JS_FreeValue(ctx, r);
			return 0;
		}
	}
	JS_FreeValue(ctx, r);
	(void)last;
	return 1;
}

int main(int argc, char **argv)
{
	const char *pre[32], *file = NULL;
	int npre = 0, strict = 0, module = 0, async = 0;
	JSRuntime *rt;
	JSContext *ctx, *c;
	int i, rc = 0;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--strict"))
			strict = 1;
		else if (!strcmp(argv[i], "--module"))
			module = 1;
		else if (!strcmp(argv[i], "--async"))
			async = 1;
		else if (!strcmp(argv[i], "--pre") && i + 1 < argc && npre < 32)
			pre[npre++] = argv[++i];
		else
			file = argv[i];
	}
	if (!file) {
		fprintf(stderr, "usage: test262_runner [--strict] [--module] [--async] [--pre file]... file\n");
		return 2;
	}
	rt = JS_NewRuntime();
	if (!rt)
		return 2;
	JS_SetMaxStackSize(rt, 1024 * 1024);
	JS_SetMemoryLimit(rt, 512u * 1024 * 1024);
	JS_SetModuleLoaderFunc(rt, NULL, load_module, NULL);
	ctx = JS_NewContext(rt);
	install_host(ctx);
	for (i = 0; i < npre; i++)
		if (!run_one(ctx, pre[i], 0, strict, 0))
			return 1;
	if (!run_one(ctx, file, module, strict, 1))
		return 1;
	for (;;) {
		int n = JS_ExecutePendingJob(rt, &c);
		if (n < 0) {
			JSValue e = JS_GetException(c);
			report_exception(c, "runtime", e);
			JS_FreeValue(c, e);
			return 1;
		}
		if (n == 0)
			break;
	}
	if (async && (async_failed || !async_done)) {
		puts(async_failed ? "RESULT fail runtime Test262Error: async test reported failure" : "RESULT noasync");
		rc = 1;
	} else
		puts("RESULT pass");
	fflush(stdout);
	/* The process exits: skip the leak-checking teardown, a test262 realm may outlive its test. */
	_Exit(rc);
}
