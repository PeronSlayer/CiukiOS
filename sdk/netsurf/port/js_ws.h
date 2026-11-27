/* SPDX-License-Identifier: GPL-2.0-only
 * fx-browser2-js round 4: the network side of the page script's WebSocket (WHATWG HTML section 9.3,
 * https://html.spec.whatwg.org/multipage/web-sockets.html) over RFC 6455 (https://www.rfc-editor.org/rfc/rfc6455).
 * The JavaScript half (the WebSocket class, its events and attributes) lives in web.js; this file owns the sockets:
 * name resolution (dns.c), a nonblocking connect, TLS for wss: (tls.c, the engine and trust anchors of the fetcher),
 * the opening handshake (section 4.1), the framing (section 5: masked client frames, fragmentation, control frames),
 * the closing handshake (section 7) and the failure rules (section 7.1.7), driven from the UI loop by a short
 * scheduler tick, so no thread is needed.
 *
 * Policy (decisions recorded in docs/validation/fx-browser2-js.md):
 *  - ws: and wss: only (the script side maps http: and https:), IPv4 addresses (the system resolver is IPv4);
 *  - the Internet Options apply as for the page's own requests: a site blocked by Internet Content settings is refused,
 *    and an HTTP proxy in use refuses the connection (CONNECT tunnelling is not implemented, so a socket would bypass
 *    the user's proxy);
 *  - the handshake carries Origin, the cookies of the equivalent http(s) URL and Sec-WebSocket-Protocol; no extension is
 *    offered (no permessage-deflate), a response that names one fails the connection;
 *  - every bound is explicit: 16 sockets per window and 32 in all, 1 MiB per message and per send queue, 8 KiB of
 *    response headers, 125-byte control frames, a 10 s opening timeout and a 5 s closing timeout.
 */
#ifndef CIUKI_JS_WS_H
#define CIUKI_JS_WS_H
#include <stddef.h>
#include <stdint.h>

struct duk_hthread;
struct nsurl;

#define CIUKI_JS_WS_PER_WINDOW 16u
#define CIUKI_JS_WS_TOTAL 32u
#define CIUKI_JS_WS_MESSAGE (1024u * 1024u)
#define CIUKI_JS_WS_HEADERS (8u * 1024u)
#define CIUKI_JS_WS_OPEN_MS 10000u
#define CIUKI_JS_WS_CLOSE_MS 5000u

/* Open connection `id` for `owner` (an opaque per-window key) to `url` (an absolute ws: or wss: URL); `protocols` is the
 * comma separated list of requested subprotocols or NULL. Returns 0 when the connection was started, -1 with *why set (a
 * static string) when it was refused; later events arrive through the handler the script registered. */
int ciuki_js_ws_open(void *owner, struct duk_hthread *ctx, struct nsurl *document, int id, const char *url,
		     const char *protocols, const char **why);

/* Queue a message: `binary` selects a binary frame, otherwise `data` is UTF-8 text. Returns 0, or -1 when the send queue
 * would exceed its bound (the connection is then failed with code 1009 semantics). */
int ciuki_js_ws_send(void *owner, int id, int binary, const void *data, size_t length);

/* Start the closing handshake (code 0: no status code); an unopened connection is failed. */
void ciuki_js_ws_close(void *owner, int id, int code, const char *reason);

/* Bytes queued by send() and not yet written to the socket (WebSocket.bufferedAmount). */
double ciuki_js_ws_buffered(void *owner, int id);

/* The window goes away: drop every connection of `owner` without events. */
void ciuki_js_ws_cancel(void *owner);

/* Connections currently open or opening (the exit report and the tests). */
unsigned ciuki_js_ws_count(void);

/* Name of the hidden global property the script's handler is stored under: handler(id, kind, a, b, c):
 *   "open"    a = chosen subprotocol ("" when none)
 *   "message" a = text (string) or bytes (ArrayBuffer), b = true for a binary message
 *   "error"   (the connection failed)
 *   "close"   a = code, b = reason, c = wasClean */
#define CIUKI_JS_WS_HANDLER "\377ciukiWs"

#endif
