/* SPDX-License-Identifier: GPL-2.0-only
 * fx-browser2-js round 4: dedicated Workers for the page script (WHATWG HTML section 10.2,
 * https://html.spec.whatwg.org/multipage/workers.html). The JavaScript half (the Worker class, the script fetch, the
 * events) lives in web.js; this file owns the threads. Each worker is a second QuickJS-ng runtime with its own heap, global
 * object and event loop in a thread of its own, so a worker's script can run without freezing the page.
 *
 * Messages (postMessage) are cloned with the engine's own structured serialization (JS_WriteObject/JS_ReadObject with object
 * references: primitives, plain objects, arrays, Date, RegExp, Map, Set, BigInt, ArrayBuffer and typed arrays, errors; a
 * function or a DOM object is a DataCloneError) into a mutex-protected queue and read by the other side's loop. Nothing but
 * those byte strings crosses between the two heaps. The page drains its queue from a scheduler tick (10 ms) on the UI thread,
 * so no script ever runs off its own thread.
 *
 * Policy (decisions recorded in docs/validation/fx-browser2-js.md):
 *  - same-origin and blob: scripts only (checked by web.js, which fetches the script text with the page's fetch);
 *  - bounds: 16 workers per window and in all (the ledger refuses sooner on a small machine), 2 MiB of heap each (reserved from the JS admission ledger before the
 *    thread starts and returned when it has ended), 256 KiB of JS stack, 512 KiB of thread stack, 1 MiB per message and
 *    64 pending messages each way;
 *  - the worker's global scope has the language (ES2023), timers, console, structured clone, Text encoding, base64,
 *    crypto.getRandomValues/randomUUID, performance.now, navigator, location, importScripts and fetch; the last two are
 *    answered by the page (the worker thread waits at most 15 s for importScripts). No DOM, WebSocket, XMLHttpRequest, Blob or
 *    nested Worker.
 */
#ifndef CIUKI_JS_WORKER_H
#define CIUKI_JS_WORKER_H
#include <stddef.h>
#include <stdint.h>

struct duk_hthread;

#define CIUKI_JS_WORKER_PER_WINDOW 16u
#define CIUKI_JS_WORKER_TOTAL 16u
#define CIUKI_JS_WORKER_HEAP (2u * 1024u * 1024u)
#define CIUKI_JS_WORKER_MESSAGE (1024u * 1024u)
#define CIUKI_JS_WORKER_PENDING 64u
#define CIUKI_JS_WORKER_IMPORT_MS 15000u

/* Reserve a worker `id` for `owner`: the slot, the heap reservation. 0, or -1 with *why. */
int ciuki_js_worker_create(void *owner, struct duk_hthread *ctx, int id, const char **why);

/* Start the thread of worker `id` on `source` (UTF-8 text); `url` is the script's URL, `origin` the page's origin, `name` the
 * Worker's name; `module` selects a module script. 0, or -1 with *why. Messages posted before this are delivered first. */
int ciuki_js_worker_run(void *owner, int id, const char *source, size_t length, const char *url, const char *origin,
			const char *name, const char *user_agent, const char *language, int module, const char **why);

/* Clone the value at stack index `idx` of `ctx` into worker `id`'s queue. 0; -1 with *why = "DataCloneError" for a value
 * that cannot be cloned; -2 when the queue is full or the worker is gone (the message is dropped). */
int ciuki_js_worker_post(void *owner, int id, struct duk_hthread *ctx, int idx, const char **why);

/* The page's answer to a worker's importScripts request `seq`: the script text, or NULL for a failed load. */
void ciuki_js_worker_reply(void *owner, int id, int seq, const char *text, size_t length);

/* worker.terminate(): stop the thread at its next interrupt check; no event follows. */
void ciuki_js_worker_terminate(void *owner, int id);

/* The window goes away: terminate every worker of `owner` without events. */
void ciuki_js_worker_cancel(void *owner);

unsigned ciuki_js_worker_count(void);

/* Name of the hidden global property the page's handler is stored under: handler(id, kind, a, b, c):
 *   "message"      a = the cloned value
 *   "messageerror" the message could not be deserialized
 *   "error"        a = message, b = file name, c = stack text (an uncaught exception in the worker)
 *   "console"      a = level (log, info, debug, warn, error), b = text
 *   "import"       a = sequence number, b = URL (answer with ciuki_js_worker_reply)
 *   "exit"         the worker ended (close() or terminate or the end of its thread) */
#define CIUKI_JS_WORKER_HANDLER "\377ciukiWorker"

#endif
