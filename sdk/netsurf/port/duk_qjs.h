/* SPDX-License-Identifier: MIT
 * fx-browser2-js: the Duktape C API subset NetSurf's generated bindings and
 * dukky.c use, implemented over QuickJS-ng (duk_qjs.c).
 *
 * NetSurf's JavaScript layer (content/handlers/javascript/duktape/dukky.c, the
 * .bnd binding bodies and the code nsgenbind generates from WebIDL) is written
 * against the Duktape value-stack API. The engine is replaced by QuickJS-ng
 * (ES2023 plus modules); the 90-odd Duktape functions the layer calls keep
 * their Duktape semantics here (value stack with frames, longjmp errors,
 * duk_safe_call, finalizers, threads with their own global object), so the
 * whole existing DOM binding set is retained instead of rewritten.
 *
 * Reference: https://duktape.org/api.html (the semantics each function
 * follows) and https://github.com/quickjs-ng/quickjs (quickjs.h).
 */
#ifndef CIUKI_DUK_QJS_H
#define CIUKI_DUK_QJS_H
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
/* Duktape's duk_config.h pulls these in; the generated bindings rely on them */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct duk_hthread duk_context;
typedef int duk_int_t;
typedef unsigned int duk_uint_t;
typedef int duk_small_int_t;
typedef unsigned int duk_small_uint_t;
typedef int duk_bool_t;
typedef int duk_idx_t;
typedef unsigned int duk_uarridx_t;
typedef int duk_ret_t;
typedef size_t duk_size_t;
typedef double duk_double_t;
typedef int duk_errcode_t;
typedef uint32_t duk_uint32_t;
typedef int32_t duk_int32_t;
typedef uint32_t duk_uint_fast32_t;
typedef int duk_codepoint_t;

typedef duk_ret_t (*duk_c_function)(duk_context *ctx);
typedef duk_ret_t (*duk_safe_call_function)(duk_context *ctx, void *udata);
typedef void *(*duk_alloc_function)(void *udata, duk_size_t size);
typedef void *(*duk_realloc_function)(void *udata, void *ptr, duk_size_t size);
typedef void (*duk_free_function)(void *udata, void *ptr);
typedef void (*duk_fatal_function)(void *udata, const char *msg);

typedef struct duk_memory_functions {
	duk_alloc_function alloc_func;
	duk_realloc_function realloc_func;
	duk_free_function free_func;
	void *udata;
} duk_memory_functions;

#define DUK_VARARGS ((duk_int_t) (-1))

/* a hidden (internal) property name: Duktape's prefix byte is 0xFF */
#define DUK_HIDDEN_SYMBOL(x) ("\xff" x)

#define DUK_EXEC_SUCCESS 0
#define DUK_EXEC_ERROR 1

#define DUK_ERR_NONE 0
#define DUK_ERR_ERROR 100
#define DUK_ERR_EVAL_ERROR 101
#define DUK_ERR_RANGE_ERROR 102
#define DUK_ERR_REFERENCE_ERROR 103
#define DUK_ERR_SYNTAX_ERROR 104
#define DUK_ERR_TYPE_ERROR 105
#define DUK_ERR_URI_ERROR 106
#define DUK_RET_ERROR (-DUK_ERR_ERROR)
#define DUK_RET_RANGE_ERROR (-DUK_ERR_RANGE_ERROR)
#define DUK_RET_SYNTAX_ERROR (-DUK_ERR_SYNTAX_ERROR)
#define DUK_RET_TYPE_ERROR (-DUK_ERR_TYPE_ERROR)

#define DUK_TYPE_NONE 0
#define DUK_TYPE_UNDEFINED 1
#define DUK_TYPE_NULL 2
#define DUK_TYPE_BOOLEAN 3
#define DUK_TYPE_NUMBER 4
#define DUK_TYPE_STRING 5
#define DUK_TYPE_OBJECT 6
#define DUK_TYPE_BUFFER 7
#define DUK_TYPE_POINTER 8
#define DUK_TYPE_LIGHTFUNC 9

#define DUK_COMPILE_EVAL (1 << 3)
#define DUK_COMPILE_FUNCTION (1 << 4)
#define DUK_COMPILE_STRICT (1 << 5)

#define DUK_DEFPROP_WRITABLE (1 << 0)
#define DUK_DEFPROP_ENUMERABLE (1 << 1)
#define DUK_DEFPROP_CONFIGURABLE (1 << 2)
#define DUK_DEFPROP_HAVE_WRITABLE (1 << 3)
#define DUK_DEFPROP_HAVE_ENUMERABLE (1 << 4)
#define DUK_DEFPROP_HAVE_CONFIGURABLE (1 << 5)
#define DUK_DEFPROP_HAVE_VALUE (1 << 6)
#define DUK_DEFPROP_HAVE_GETTER (1 << 7)
#define DUK_DEFPROP_HAVE_SETTER (1 << 8)
#define DUK_DEFPROP_FORCE (1 << 9)

#define DUK_GC_COMPACT (1 << 0)

#define DUK_BUFOBJ_UINT8CLAMPEDARRAY 9

/* heap and threads */
duk_context *duk_create_heap(duk_alloc_function alloc_func,
		duk_realloc_function realloc_func, duk_free_function free_func,
		void *heap_udata, duk_fatal_function fatal_handler);
void duk_destroy_heap(duk_context *ctx);
duk_idx_t duk_push_thread(duk_context *ctx);
duk_context *duk_require_context(duk_context *ctx, duk_idx_t idx);
void duk_set_global_object(duk_context *ctx);
void duk_gc(duk_context *ctx, duk_uint_t flags);
void duk_get_memory_functions(duk_context *ctx, duk_memory_functions *out);

/* stack */
duk_idx_t duk_normalize_index(duk_context *ctx, duk_idx_t idx);
duk_idx_t duk_get_top(duk_context *ctx);
void duk_set_top(duk_context *ctx, duk_idx_t idx);
void duk_pop(duk_context *ctx);
void duk_pop_2(duk_context *ctx);
void duk_pop_3(duk_context *ctx);
void duk_pop_n(duk_context *ctx, duk_idx_t count);
void duk_dup(duk_context *ctx, duk_idx_t from_idx);
void duk_dup_top(duk_context *ctx);
void duk_insert(duk_context *ctx, duk_idx_t to_idx);
void duk_replace(duk_context *ctx, duk_idx_t to_idx);
void duk_remove(duk_context *ctx, duk_idx_t idx);

/* push */
void duk_push_undefined(duk_context *ctx);
void duk_push_null(duk_context *ctx);
void duk_push_boolean(duk_context *ctx, duk_bool_t val);
void duk_push_bool(duk_context *ctx, duk_bool_t val);
void duk_push_number(duk_context *ctx, duk_double_t val);
void duk_push_int(duk_context *ctx, duk_int_t val);
void duk_push_uint(duk_context *ctx, duk_uint_t val);
const char *duk_push_string(duk_context *ctx, const char *str);
const char *duk_push_lstring(duk_context *ctx, const char *str, duk_size_t len);
void duk_push_pointer(duk_context *ctx, void *p);
const char *duk_push_sprintf(duk_context *ctx, const char *fmt, ...);
void duk_push_this(duk_context *ctx);
void duk_push_global_object(duk_context *ctx);
duk_idx_t duk_push_object(duk_context *ctx);
duk_idx_t duk_push_array(duk_context *ctx);
duk_idx_t duk_push_c_function(duk_context *ctx, duk_c_function func, duk_idx_t nargs);
duk_idx_t duk_push_error_object(duk_context *ctx, duk_errcode_t err_code, const char *fmt, ...);
void *duk_push_buffer(duk_context *ctx, duk_size_t size, duk_bool_t dynamic);
/* the bytes of an ArrayBuffer or typed array at idx (valid while the value is on the stack), NULL when it is neither */
void *duk_get_buffer_data(duk_context *ctx, duk_idx_t idx, duk_size_t *out_size);
/* structured clone for Worker.postMessage: the engine's own serialisation of the value at idx (object references kept, so
 * cycles and shared structure survive; functions and host objects fail) as a malloc'd byte string, NULL on failure (the
 * pending exception is cleared); and the inverse, which pushes the value and returns 0, or returns -1 pushing nothing. */
uint8_t *duk_qjs_serialize(duk_context *ctx, duk_idx_t idx, size_t *out_length);
int duk_qjs_deserialize(duk_context *ctx, const uint8_t *data, size_t length);
void duk_push_buffer_object(duk_context *ctx, duk_idx_t idx_buffer,
		duk_size_t byte_offset, duk_size_t byte_length, duk_uint_t flags);
const char *duk_push_context_dump(duk_context *ctx);

/* inspect */
duk_int_t duk_get_type(duk_context *ctx, duk_idx_t idx);
duk_bool_t duk_check_type(duk_context *ctx, duk_idx_t idx, duk_int_t type);
duk_bool_t duk_is_undefined(duk_context *ctx, duk_idx_t idx);
duk_bool_t duk_is_null(duk_context *ctx, duk_idx_t idx);
duk_bool_t duk_is_boolean(duk_context *ctx, duk_idx_t idx);
duk_bool_t duk_is_number(duk_context *ctx, duk_idx_t idx);
duk_bool_t duk_is_string(duk_context *ctx, duk_idx_t idx);
duk_bool_t duk_get_boolean(duk_context *ctx, duk_idx_t idx);
duk_bool_t duk_get_bool(duk_context *ctx, duk_idx_t idx);
duk_double_t duk_get_number(duk_context *ctx, duk_idx_t idx);
duk_int_t duk_get_int(duk_context *ctx, duk_idx_t idx);
duk_uint_t duk_get_uint(duk_context *ctx, duk_idx_t idx);
const char *duk_get_string(duk_context *ctx, duk_idx_t idx);
const char *duk_get_lstring(duk_context *ctx, duk_idx_t idx, duk_size_t *out_len);
void *duk_get_pointer(duk_context *ctx, duk_idx_t idx);
void *duk_get_heapptr(duk_context *ctx, duk_idx_t idx);
duk_size_t duk_get_length(duk_context *ctx, duk_idx_t idx);
duk_bool_t duk_strict_equals(duk_context *ctx, duk_idx_t idx1, duk_idx_t idx2);
duk_bool_t duk_opt_boolean(duk_context *ctx, duk_idx_t idx, duk_bool_t def);
duk_bool_t duk_require_boolean(duk_context *ctx, duk_idx_t idx);
duk_double_t duk_require_number(duk_context *ctx, duk_idx_t idx);
duk_int_t duk_require_int(duk_context *ctx, duk_idx_t idx);
const char *duk_require_string(duk_context *ctx, duk_idx_t idx);
const char *duk_require_lstring(duk_context *ctx, duk_idx_t idx, duk_size_t *out_len);

/* coerce */
duk_bool_t duk_to_boolean(duk_context *ctx, duk_idx_t idx);
duk_int_t duk_to_int(duk_context *ctx, duk_idx_t idx);
duk_uint_t duk_to_uint(duk_context *ctx, duk_idx_t idx);
duk_uint32_t duk_to_uint32(duk_context *ctx, duk_idx_t idx);
const char *duk_to_string(duk_context *ctx, duk_idx_t idx);
const char *duk_to_lstring(duk_context *ctx, duk_idx_t idx, duk_size_t *out_len);
const char *duk_safe_to_string(duk_context *ctx, duk_idx_t idx);
const char *duk_safe_to_lstring(duk_context *ctx, duk_idx_t idx, duk_size_t *out_len);
const char *duk_safe_to_stacktrace(duk_context *ctx, duk_idx_t idx);
void duk_concat(duk_context *ctx, duk_idx_t count);

/* properties */
duk_bool_t duk_get_prop(duk_context *ctx, duk_idx_t obj_idx);
duk_bool_t duk_get_prop_string(duk_context *ctx, duk_idx_t obj_idx, const char *key);
duk_bool_t duk_get_prop_index(duk_context *ctx, duk_idx_t obj_idx, duk_uarridx_t arr_idx);
duk_bool_t duk_put_prop(duk_context *ctx, duk_idx_t obj_idx);
duk_bool_t duk_put_prop_string(duk_context *ctx, duk_idx_t obj_idx, const char *key);
duk_bool_t duk_put_prop_index(duk_context *ctx, duk_idx_t obj_idx, duk_uarridx_t arr_idx);
duk_bool_t duk_del_prop(duk_context *ctx, duk_idx_t obj_idx);
duk_bool_t duk_del_prop_string(duk_context *ctx, duk_idx_t obj_idx, const char *key);
duk_bool_t duk_del_prop_index(duk_context *ctx, duk_idx_t obj_idx, duk_uarridx_t arr_idx);
duk_bool_t duk_has_prop(duk_context *ctx, duk_idx_t obj_idx);
duk_bool_t duk_get_global_string(duk_context *ctx, const char *key);
duk_bool_t duk_put_global_string(duk_context *ctx, const char *key);
void duk_def_prop(duk_context *ctx, duk_idx_t obj_idx, duk_uint_t flags);
void duk_get_prototype(duk_context *ctx, duk_idx_t idx);
void duk_set_prototype(duk_context *ctx, duk_idx_t idx);
void duk_set_finalizer(duk_context *ctx, duk_idx_t idx);

/* calls and compilation */
void duk_call(duk_context *ctx, duk_idx_t nargs);
duk_int_t duk_pcall(duk_context *ctx, duk_idx_t nargs);
duk_int_t duk_pcall_method(duk_context *ctx, duk_idx_t nargs);
duk_int_t duk_safe_call(duk_context *ctx, duk_safe_call_function func, void *udata,
		duk_idx_t nargs, duk_idx_t nrets);
duk_int_t duk_pcompile_lstring_filename(duk_context *ctx, duk_uint_t flags,
		const char *src, duk_size_t len);
duk_int_t duk_pcompile(duk_context *ctx, duk_uint_t flags);

/* errors: these do not return, but are declared to give duk_ret_t so that
 * "return duk_error(...)" compiles as in Duktape */
duk_ret_t duk_error(duk_context *ctx, duk_errcode_t err_code, const char *fmt, ...)
	__attribute__((noreturn, format(printf, 3, 4)));
duk_ret_t duk_generic_error(duk_context *ctx, const char *fmt, ...)
	__attribute__((noreturn, format(printf, 2, 3)));

/* fx-browser2-js additions (not Duktape): promise jobs and modules */
/** Run the pending promise jobs of the heap (after each script, timer or
 *  event callback). Returns the number of jobs run. */
int duk_qjs_run_jobs(duk_context *ctx);
/** Evaluate \a src as an ES module (type=module). Stack: nothing; pushes
 *  the evaluation promise's settled result or an error; returns
 *  DUK_EXEC_SUCCESS or DUK_EXEC_ERROR. */
duk_int_t duk_qjs_eval_module(duk_context *ctx, const char *src, duk_size_t len,
		const char *filename);
/** Compile \a src as a module without running it. Pushes nothing on success
 *  (DUK_EXEC_SUCCESS) or the error (DUK_EXEC_ERROR). */
duk_int_t duk_qjs_compile_module(duk_context *ctx, const char *src, duk_size_t len,
		const char *filename);
/** Register the source of module \a name (an absolute URL) for the module loader: a module run later may
 *  import it. Bounded (128 modules, 8 MiB). Returns 0, or -1 when the bound or memory is exhausted. */
int duk_qjs_module_define(duk_context *ctx, const char *name, const char *src, duk_size_t len);
/** After duk_qjs_eval_module failed: the number of import specifiers (absolute URLs) the loader could not
 *  serve, and the one at \a index. Define them and run the module again. */
unsigned duk_qjs_module_missing(duk_context *ctx, unsigned index, const char **name);
/** Import map (HTML "import maps"): one entry \a key -> \a target (an absolute URL) of the top-level imports
 *  (\a scope NULL) or of the scope \a scope (an absolute URL). Bounded (256 entries, 256 KiB). 0 or -1. */
int duk_qjs_importmap_add(duk_context *ctx, const char *scope, const char *key, const char *target);
/** HTML "resolve a module specifier" with the page's import map: a malloc'ed absolute URL, or NULL when a bare
 *  specifier has no mapping (or memory ran out). */
char *duk_qjs_module_resolve(duk_context *ctx, const char *spec, const char *base);
/** Answer dynamic import() request \a id (the handler in the global's hidden "ciukiDyn" property received it):
 *  \a ok with the module graph defined, or an error \a message. */
void duk_qjs_dynamic_finish(duk_context *ctx, int id, int ok, const char *message);
/** Memory limit of the heap in bytes (0 = none), see JS_SetMemoryLimit. */
void duk_qjs_set_memory_limit(duk_context *ctx, duk_size_t bytes);
/** The C stack the interpreter may use, see JS_SetMaxStackSize. */
void duk_qjs_set_stack_limit(duk_context *ctx, duk_size_t bytes);

#endif
