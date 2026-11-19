/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETSURF_JS_BYTECODE_H
#define CIUKI_NETSURF_JS_BYTECODE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* fx-nsresponsive round 3: scripts are compiled once and, when large,
 * away from the UI thread.
 *
 * T23 da2b6d17 (Wikipedia, Pentium III): one scheduler turn held the
 * browser 1,264 ms; the page's 791 KB MediaWiki module batch arrived just
 * before it, and QuickJS compiled and ran it in that turn. Every page also
 * recompiled the 140 KB web API polyfill (web.js) in its first turn: the
 * start page's 168-197 ms first turn on the T23 model.
 *
 * Model: Firefox compiles a large external script off the main thread
 * (ScriptLoader "off-thread compile" since Firefox 26, JS::CompileOffThread,
 * now JS::CompileToStencilOffThread) and runs the result on the main thread
 * when its parser or the async-script queue reaches it; Chrome and Firefox
 * keep compiled code for scripts they have seen (V8 code cache, the
 * SpiderMonkey/JSBC bytecode cache). Here:
 *
 * - The QuickJS shim (duk_qjs.c) keeps the serialised bytecode
 *   (JS_WriteObject, JS_WRITE_OBJ_BYTECODE) of every script source of at
 *   least CIUKI_JS_CACHE_MIN bytes it compiled, keyed by length, a 64-bit
 *   FNV-1a hash of the text, the file name and strict mode, in a process
 *   cache of CIUKI_JS_CACHE_BYTES (least recently used out). A later compile
 *   of the same text reads it back (JS_ReadObject) instead of parsing:
 *   built-in polyfills from the second page on, scripts shared by pages of
 *   a site, reloads. The bytes come only from this process's own writer.
 * - The JavaScript content handler (patch 0063, content/handlers/javascript/
 *   content.c) hands a fetched script of at least CIUKI_JS_BACKGROUND_MIN
 *   bytes to one worker thread with its own QuickJS runtime, at
 *   THREAD_PRIORITY_BELOW_NORMAL, and reports the script DONE only when its
 *   bytecode is in the cache. The page's parser and async queue wait for
 *   DONE exactly as they wait for the fetch, so script order and semantics
 *   are unchanged; the UI thread keeps handling input and painting
 *   meanwhile. Running the script stays on the UI thread (one JS heap per
 *   page, as in every browser). A failed background compile still reports
 *   DONE: the UI thread compiles the text again and reports the error as
 *   before. CIUKI_NETSURF_JS_BACKGROUND=0 (host negative control) and
 *   CIUKI_NETSURF_JS_CACHE=0 switch each part off. */
#define CIUKI_JS_CACHE_MIN 4096u
/* QuickJS keeps each function's source text for Function.prototype.toString
 * (pages feature-test functions with it), so full bytecode is about four
 * times the script: 3.15 MB for an 809 KB module batch, 407 KB for web.js.
 * One entry may use the whole budget. */
#define CIUKI_JS_CACHE_BYTES (8u * 1024u * 1024u)
#define CIUKI_JS_BACKGROUND_MIN 32768u
/* The shim truncates a script name to this many bytes (duk_qjs.c). */
#define CIUKI_JS_NAME_MAX 127u
struct ciuki_js_job;
/* NULL: compile on the UI thread as before (small script, background off,
 * no thread or memory). The text is copied. */
struct ciuki_js_job *ciuki_js_compile_start(const uint8_t *src, size_t len, const char *name);
/* The bytecode is in the cache, or the compile failed: report DONE. */
bool ciuki_js_compile_finished(struct ciuki_js_job *job);
/* Forget the job (finished or not; the worker drops an abandoned one). */
void ciuki_js_compile_release(struct ciuki_js_job *job);
/* Compile on the worker with no one waiting (the browser's built-in web
 * API polyfill at start-up, dukky.c js_initialise): the first page's
 * script thread then reads its bytecode. */
void ciuki_js_compile_prewarm(const uint8_t *src, size_t len, const char *name);
bool ciuki_js_background_enabled(void);
bool ciuki_js_cache_enabled(void);
struct ciuki_js_cache_stats {
    uint64_t hits, misses, stores, evictions, entries, bytes;
    uint64_t jobs, jobs_ok, jobs_failed, jobs_abandoned;
    uint64_t joins;           /* UI-thread compiles that waited for the worker's job */
    uint64_t job_max_ms;      /* longest background compile, worker wall time */
    uint64_t job_bytes_max;   /* largest script compiled in the background */
};
/* A copy taken under the cache lock. */
void ciuki_js_cache_stats_get(struct ciuki_js_cache_stats *out);
#endif
