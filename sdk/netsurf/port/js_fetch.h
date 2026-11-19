/* SPDX-License-Identifier: GPL-2.0-only
 * fx-browser2-js: the network side of the page script's fetch() (WHATWG Fetch,
 * https://fetch.spec.whatwg.org/). The JavaScript half (Headers, Request,
 * Response, fetch) lives in web.js; this file starts a NetSurf fetch on behalf
 * of one window, collects the response and calls the script back.
 *
 * Policy (decisions recorded in docs/validation/fx-browser2-js.md):
 *  - http(s) only, GET and POST;
 *  - the Fetch standard's CORS protocol for requests to another origin (a file: document has an opaque origin
 *    and every http(s) URL is another origin to it): mode cors (the default) with the CORS check of the response
 *    (Access-Control-Allow-Origin / -Allow-Credentials), a CORS-preflight (OPTIONS with Access-Control-Request-*)
 *    for non-CORS-safelisted request headers, a bounded preflight cache, response headers filtered to the
 *    CORS-safelisted names and Access-Control-Expose-Headers; mode no-cors answers with an opaque response; mode
 *    same-origin refuses. Credentials mode: omit, same-origin (the default: cookies are sent only to the
 *    document's own origin) and include (cookies sent, and the response must allow credentials);
 *  - cookies and the user's Internet Options come from the common fetcher (fetch_ciuki.c), exactly as for the
 *    page's own resources; "no credentials" is passed to it as the private header line X-Ciuki-Credentials: omit;
 *  - redirects are followed (at most 8, a POST becomes a GET); a cross-origin redirect after a preflight is an error;
 *    redirect mode "error" fails on the first redirect and "manual" answers with the opaque-redirect filtered response
 *    (type "opaqueredirect", status 0, no headers, no body) without following it;
 *  - every bound is explicit: 16 requests per window, 2 MiB of body, 32 KiB of response headers, 64 KiB request
 *    body (the fetcher's own limit), 32 preflight cache entries of at most 600 s.
 */
#ifndef CIUKI_JS_FETCH_H
#define CIUKI_JS_FETCH_H
#include <stddef.h>

struct duk_hthread;
struct nsurl;

#define CIUKI_JS_FETCH_PER_WINDOW 16u
#define CIUKI_JS_FETCH_BODY (2u * 1024u * 1024u)
#define CIUKI_JS_FETCH_HEADERS (32u * 1024u)
#define CIUKI_JS_FETCH_MAX_REDIRECTS 8u

/* Start request `id` for `owner` (an opaque per-window key). `document` is the page URL. `headers` is
 * "Name: value\n" lines. `mode` is "cors" (NULL), "same-origin" or "no-cors"; `credentials` is "same-origin" (NULL),
 * "omit" or "include"; `redirect` is "follow" (NULL), "error" or "manual". Returns 0 on success; the answer arrives later through the handler the script
 * registered (see ciuki_js_fetch_handler_key). On refusal returns -1 and sets *why (a static string). */
int ciuki_js_fetch_start(void *owner, struct duk_hthread *ctx, struct nsurl *document, int id,
			 const char *url, const char *method, const char *headers,
			 const char *body, size_t body_length, const char *mode, const char *credentials,
			 const char *redirect, const char **why);

/* The script aborted request `id`: forget it, deliver nothing. */
void ciuki_js_fetch_abort(void *owner, int id);

/* The window goes away: abort and forget every request of `owner`. */
void ciuki_js_fetch_cancel(void *owner);

/* Name of the hidden global property the handler is stored under (Duktape-style internal key). */
#define CIUKI_JS_FETCH_HANDLER "\377ciukiFetch"

#endif
