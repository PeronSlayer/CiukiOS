/* SPDX-License-Identifier: GPL-2.0-only
 * fx-browser2-js round 4: WebSocket client (RFC 6455) for the page script. See js_ws.h for the policy. */
#include "js_ws.h"
#include "duk_qjs.h"
#include "dns.h"
#include "tls.h"
#include "testmode.h"
#include "apps/control/internet_storage.h"
#include "content/urldb.h"
#include "utils/errors.h"
#include "utils/nsoption.h"
#include "utils/nsurl.h"
#include "netsurf/misc.h"
#include "desktop/gui_internal.h"
#include <arpa/inet.h>
#include <bearssl.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define TICK_MS 10
#define IO_BUDGET 16384u
#define MAX_FRAME_HEADER 14u

enum state { S_DNS, S_CONNECT, S_HANDSHAKE, S_OPEN, S_CLOSING, S_DONE };

struct ws {
	struct ws *next;
	void *owner;
	duk_context *ctx;
	int id;
	enum state state;
	bool detached;		/* the window is gone: no more events */
	bool failed;		/* the connection was failed (error event before close) */
	int fd;
	struct ciuki_tls *tls;
	uint64_t dns_token;
	struct sockaddr_in addr;
	char host[254];
	unsigned port;
	bool secure;
	char *target;		/* path and query */
	char key[25];		/* Sec-WebSocket-Key (base64) */
	char *protocols;	/* requested, comma separated */
	char protocol[64];	/* chosen */
	uint8_t *in;
	size_t in_len, in_cap;
	uint8_t *out;
	size_t out_len, out_sent, out_cap;
	size_t queued;		/* payload bytes of send() not yet written, for bufferedAmount */
	size_t out_frames_end;	/* out offset after which queued payload is counted */
	uint8_t *msg;
	size_t msg_len, msg_cap;
	int msg_opcode;		/* 1 text, 2 binary, 0 none */
	bool close_sent, close_received;
	unsigned close_code;	/* of the peer's close frame; 1005 when it had none */
	char close_reason[124];
	uint64_t started_ms, close_ms;
	bool transmitted;
	bool kill;		/* fail at the next tick (a failure the script's own call caused: events are never synchronous) */
};

static struct ws *sockets;
static struct ciuki_dns *dns;
static bool ticking, in_tick, sweep;

static uint64_t now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t) ts.tv_sec * 1000u + (uint64_t) ts.tv_nsec / 1000000u;
}

/* ---- small helpers ---------------------------------------------------------------------------------------------- */

static void b64(const uint8_t *in, size_t n, char *out)
{
	static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	size_t i, o = 0;
	for (i = 0; i + 2 < n; i += 3) {
		unsigned v = (unsigned) in[i] << 16 | (unsigned) in[i + 1] << 8 | in[i + 2];
		out[o++] = A[v >> 18]; out[o++] = A[(v >> 12) & 63]; out[o++] = A[(v >> 6) & 63]; out[o++] = A[v & 63];
	}
	if (n - i == 1) {
		unsigned v = (unsigned) in[i] << 16;
		out[o++] = A[v >> 18]; out[o++] = A[(v >> 12) & 63]; out[o++] = '='; out[o++] = '=';
	} else if (n - i == 2) {
		unsigned v = (unsigned) in[i] << 16 | (unsigned) in[i + 1] << 8;
		out[o++] = A[v >> 18]; out[o++] = A[(v >> 12) & 63]; out[o++] = A[(v >> 6) & 63]; out[o++] = '=';
	}
	out[o] = 0;
}

/* RFC 6455 section 1.3: Sec-WebSocket-Accept = base64(SHA-1(key + GUID)) */
static void accept_for(const char *key, char out[29])
{
	static const char guid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
	br_sha1_context c;
	uint8_t digest[20];
	br_sha1_init(&c);
	br_sha1_update(&c, key, strlen(key));
	br_sha1_update(&c, guid, sizeof(guid) - 1);
	br_sha1_out(&c, digest);
	b64(digest, sizeof(digest), out);
}

/* RFC 3629 well-formed UTF-8 (no surrogates, no overlongs, at most U+10FFFF) */
static bool utf8_valid(const uint8_t *s, size_t n)
{
	size_t i = 0;
	while (i < n) {
		uint8_t c = s[i];
		if (c < 0x80) { i++; continue; }
		if (c >= 0xc2 && c <= 0xdf) {
			if (i + 1 >= n || (s[i + 1] & 0xc0) != 0x80) return false;
			i += 2;
		} else if (c >= 0xe0 && c <= 0xef) {
			if (i + 2 >= n || (s[i + 1] & 0xc0) != 0x80 || (s[i + 2] & 0xc0) != 0x80) return false;
			if (c == 0xe0 && s[i + 1] < 0xa0) return false;
			if (c == 0xed && s[i + 1] > 0x9f) return false;
			i += 3;
		} else if (c >= 0xf0 && c <= 0xf4) {
			if (i + 3 >= n || (s[i + 1] & 0xc0) != 0x80 || (s[i + 2] & 0xc0) != 0x80 || (s[i + 3] & 0xc0) != 0x80) return false;
			if (c == 0xf0 && s[i + 1] < 0x90) return false;
			if (c == 0xf4 && s[i + 1] > 0x8f) return false;
			i += 4;
		} else {
			return false;
		}
	}
	return true;
}

static bool grow(uint8_t **buf, size_t *cap, size_t need)
{
	size_t want;
	uint8_t *n;
	if (need <= *cap) return true;
	want = *cap ? *cap : 256;
	while (want < need) want *= 2;
	n = realloc(*buf, want);
	if (!n) return false;
	*buf = n;
	*cap = want;
	return true;
}

static bool out_append(struct ws *w, const void *data, size_t n)
{
	if (!grow(&w->out, &w->out_cap, w->out_len + n)) return false;
	memcpy(w->out + w->out_len, data, n);
	w->out_len += n;
	return true;
}

/* ---- events into the script ------------------------------------------------------------------------------------------- */

static void emit(struct ws *w, const char *kind, int argc, const void *a, size_t alen, int b, int c)
{
	duk_context *ctx = w->ctx;
	int n = 2;
	if (w->detached || ctx == NULL) return;
	duk_push_global_object(ctx);
	duk_get_prop_string(ctx, -1, CIUKI_JS_WS_HANDLER);
	duk_push_int(ctx, w->id);
	duk_push_string(ctx, kind);
	if (!strcmp(kind, "message")) {
		if (b) {
			uint8_t *p = duk_push_buffer(ctx, alen, 0);
			if (alen) memcpy(p, a, alen);
		} else {
			duk_push_lstring(ctx, a ? (const char *) a : "", alen);
		}
		duk_push_boolean(ctx, b);
		n += 2;
	} else if (!strcmp(kind, "open")) {
		duk_push_string(ctx, a ? (const char *) a : "");
		n += 1;
	} else if (!strcmp(kind, "close")) {
		duk_push_int(ctx, b);
		duk_push_lstring(ctx, a ? (const char *) a : "", alen);
		duk_push_boolean(ctx, c);
		n += 3;
	}
	(void) argc;
	(void) duk_pcall(ctx, n);
	duk_pop_2(ctx);
}

/* ---- connection teardown ---------------------------------------------------------------------------------------------- */

static void drop(struct ws *w)
{
	if (w->dns_token && dns) ciuki_dns_cancel(dns, w->dns_token);
	w->dns_token = 0;
	if (w->fd >= 0) close(w->fd);
	w->fd = -1;
	ciuki_tls_free(w->tls);
	w->tls = NULL;
	w->state = S_DONE;
	sweep = true;
}

static void free_ws(struct ws *w)
{
	free(w->target);
	free(w->protocols);
	free(w->in);
	free(w->out);
	free(w->msg);
	free(w);
}

static void collect(void)
{
	struct ws **p = &sockets;
	sweep = false;
	while (*p) {
		if ((*p)->state == S_DONE) {
			struct ws *dead = *p;
			*p = dead->next;
			free_ws(dead);
		} else {
			p = &(*p)->next;
		}
	}
}

/* the connection is over: the close event (preceded by error when it was failed) and the end of the object */
static void finish(struct ws *w, unsigned code, const char *reason, bool clean)
{
	if (w->state == S_DONE) return;
	drop(w);
	if (w->failed) emit(w, "error", 0, NULL, 0, 0, 0);
	emit(w, "close", 0, reason ? reason : "", reason ? strlen(reason) : 0, (int) code, clean);
}

/* RFC 6455 section 7.1.7, "fail the WebSocket connection": a close frame with `code` when the connection was open, then
 * the transport is dropped; the script sees error and close (1006, not clean). */
static void send_close_frame(struct ws *w, unsigned code, const char *reason);

static void fail(struct ws *w, unsigned code)
{
	if (w->state == S_DONE) return;
	w->failed = true;
	if (w->state == S_OPEN && !w->close_sent && w->fd >= 0 && code) {
		send_close_frame(w, code, "");
		/* best effort: one write of whatever is queued */
		if (!w->tls && w->out_sent < w->out_len)
			(void) send(w->fd, w->out + w->out_sent, w->out_len - w->out_sent, MSG_NOSIGNAL);
	}
	finish(w, 1006, "", false);
}

/* ---- frames --------------------------------------------------------------------------------------------------------- */

static void make_frame(struct ws *w, unsigned opcode, const void *data, size_t n)
{
	uint8_t head[MAX_FRAME_HEADER], mask[4];
	size_t h = 0, i;
	uint8_t *dst;
	head[h++] = (uint8_t) (0x80u | opcode);
	if (n < 126) {
		head[h++] = (uint8_t) (0x80u | n);
	} else if (n < 65536) {
		head[h++] = 0x80u | 126;
		head[h++] = (uint8_t) (n >> 8);
		head[h++] = (uint8_t) n;
	} else {
		head[h++] = 0x80u | 127;
		for (i = 0; i < 8; i++) head[h++] = (uint8_t) ((uint64_t) n >> (56 - 8 * i));
	}
	if (getentropy(mask, sizeof(mask)) != 0) memset(mask, 0x5a, sizeof(mask));
	memcpy(head + h, mask, 4);
	h += 4;
	if (!grow(&w->out, &w->out_cap, w->out_len + h + n)) return;
	memcpy(w->out + w->out_len, head, h);
	dst = w->out + w->out_len + h;
	for (i = 0; i < n; i++) dst[i] = ((const uint8_t *) data)[i] ^ mask[i & 3];
	w->out_len += h + n;
}

static void send_close_frame(struct ws *w, unsigned code, const char *reason)
{
	uint8_t body[125];
	size_t n = 0, r = reason ? strlen(reason) : 0;
	if (w->close_sent) return;
	if (code) {
		body[n++] = (uint8_t) (code >> 8);
		body[n++] = (uint8_t) code;
		if (r > 123) r = 123;
		memcpy(body + n, reason, r);
		n += r;
	}
	make_frame(w, 8, body, n);
	w->close_sent = true;
	w->close_ms = now_ms();
}

static bool valid_close_code(unsigned c)
{
	return (c >= 1000 && c <= 1003) || (c >= 1007 && c <= 1011) || (c >= 3000 && c <= 4999);
}

static void deliver_message(struct ws *w)
{
	int binary = w->msg_opcode == 2;
	if (!binary && !utf8_valid(w->msg, w->msg_len)) {
		fail(w, 1007);
		return;
	}
	w->msg_opcode = 0;
	emit(w, "message", 0, w->msg, w->msg_len, binary, 0);
	w->msg_len = 0;
}

/* One frame at in[0..]; returns the bytes consumed, 0 when incomplete, -1 when the connection failed. */
static long parse_frame(struct ws *w)
{
	const uint8_t *p = w->in;
	size_t n = w->in_len, h = 2, i;
	uint64_t len;
	unsigned opcode;
	bool fin;
	if (n < 2) return 0;
	fin = p[0] & 0x80;
	opcode = p[0] & 0x0f;
	if (p[0] & 0x70) { fail(w, 1002); return -1; }		/* reserved bits: no extension was negotiated */
	if (p[1] & 0x80) { fail(w, 1002); return -1; }		/* servers do not mask (section 5.1) */
	len = p[1] & 0x7f;
	if (len == 126) {
		if (n < 4) return 0;
		len = (uint64_t) p[2] << 8 | p[3];
		h = 4;
	} else if (len == 127) {
		if (n < 10) return 0;
		len = 0;
		for (i = 0; i < 8; i++) len = len << 8 | p[2 + i];
		if (len >> 63) { fail(w, 1002); return -1; }
		h = 10;
	}
	if ((opcode >= 3 && opcode <= 7) || opcode > 10) { fail(w, 1002); return -1; }
	if (opcode >= 8 && (len > 125 || !fin)) { fail(w, 1002); return -1; }
	if (len > CIUKI_JS_WS_MESSAGE) { fail(w, 1009); return -1; }
	if (n < h + len) return 0;
	p += h;
	switch (opcode) {
	case 0:	/* continuation */
	case 1:
	case 2:
		if (opcode == 0 ? w->msg_opcode == 0 : w->msg_opcode != 0) { fail(w, 1002); return -1; }
		if (opcode) w->msg_opcode = (int) opcode;
		if (w->msg_len + len > CIUKI_JS_WS_MESSAGE) { fail(w, 1009); return -1; }
		if (!grow(&w->msg, &w->msg_cap, w->msg_len + (size_t) len + 1)) { fail(w, 1009); return -1; }
		memcpy(w->msg + w->msg_len, p, (size_t) len);
		w->msg_len += (size_t) len;
		if (fin && w->state == S_OPEN) deliver_message(w);
		else if (fin) w->msg_len = 0, w->msg_opcode = 0;
		break;
	case 8: {	/* close */
		unsigned code = 1005;
		char reason[124];
		size_t r = 0;
		if (len == 1) { fail(w, 1002); return -1; }
		if (len >= 2) {
			code = (unsigned) p[0] << 8 | p[1];
			if (!valid_close_code(code)) { fail(w, 1002); return -1; }
			r = (size_t) len - 2;
			if (!utf8_valid(p + 2, r)) { fail(w, 1007); return -1; }
			memcpy(reason, p + 2, r);
		}
		reason[r] = 0;
		w->close_received = true;
		w->close_code = code;
		memcpy(w->close_reason, reason, r + 1);
		if (!w->close_sent) {
			/* echo the status code (section 5.5.1) and wait for the frame to be written */
			send_close_frame(w, code == 1005 ? 0 : code, "");
		}
		w->state = S_CLOSING;
		break;
	}
	case 9:		/* ping: pong with the same payload (section 5.5.2) */
		if (w->state == S_OPEN) make_frame(w, 10, p, (size_t) len);
		break;
	default:	/* pong */
		break;
	}
	return (long) (h + len);
}

static void consume(struct ws *w, size_t n)
{
	memmove(w->in, w->in + n, w->in_len - n);
	w->in_len -= n;
}

/* RFC 6455 section 4.1 steps 41-42: validate the server's handshake response */
static bool handshake_response(struct ws *w, size_t end)
{
	char *text = malloc(end + 1), *line, *save = NULL;
	char accept[29];
	bool upgrade = false, connection = false, accepted = false, status = false;
	size_t ln = 0;
	if (!text) return false;
	memcpy(text, w->in, end);
	text[end] = 0;
	accept_for(w->key, accept);
	for (line = strtok_r(text, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save), ln++) {
		char *colon, *value;
		if (ln == 0) {
			status = !strncmp(line, "HTTP/1.1 101", 12) && (line[12] == ' ' || line[12] == 0);
			continue;
		}
		colon = strchr(line, ':');
		if (!colon) continue;
		*colon = 0;
		value = colon + 1;
		while (*value == ' ' || *value == '\t') value++;
		if (!strcasecmp(line, "Upgrade")) {
			upgrade = !strcasecmp(value, "websocket");
		} else if (!strcasecmp(line, "Connection")) {
			char *tok, *s2 = NULL, *copy = strdup(value);
			if (copy) {
				for (tok = strtok_r(copy, ", \t", &s2); tok; tok = strtok_r(NULL, ", \t", &s2))
					if (!strcasecmp(tok, "upgrade")) connection = true;
				free(copy);
			}
		} else if (!strcasecmp(line, "Sec-WebSocket-Accept")) {
			accepted = !strcmp(value, accept);
		} else if (!strcasecmp(line, "Sec-WebSocket-Extensions")) {
			free(text);
			return false;	/* none was offered (section 4.1 step 41.4) */
		} else if (!strcasecmp(line, "Sec-WebSocket-Protocol")) {
			bool found = false;
			char *tok, *s2 = NULL, *copy = w->protocols ? strdup(w->protocols) : NULL;
			if (copy) {
				for (tok = strtok_r(copy, ", ", &s2); tok; tok = strtok_r(NULL, ", ", &s2))
					if (!strcmp(tok, value)) found = true;
				free(copy);
			}
			if (!found || w->protocol[0] || strlen(value) >= sizeof(w->protocol)) {
				free(text);
				return false;	/* a protocol that was not requested, or two of them */
			}
			snprintf(w->protocol, sizeof(w->protocol), "%s", value);
		}
	}
	free(text);
	return status && upgrade && connection && accepted;
}

static void process_input(struct ws *w)
{
	for (;;) {
		long used;
		if (w->state == S_HANDSHAKE) {
			size_t i, end = 0;
			for (i = 0; i + 3 < w->in_len; i++)
				if (!memcmp(w->in + i, "\r\n\r\n", 4)) { end = i + 4; break; }
			if (!end) {
				if (w->in_len > CIUKI_JS_WS_HEADERS) fail(w, 0);
				return;
			}
			if (!handshake_response(w, end)) { fail(w, 0); return; }
			consume(w, end);
			w->state = S_OPEN;
			emit(w, "open", 0, w->protocol, 0, 0, 0);
			continue;
		}
		if (w->state != S_OPEN && w->state != S_CLOSING) return;
		if (w->in_len == 0) return;
		used = parse_frame(w);
		if (used <= 0) return;
		if (w->state == S_DONE) return;
		consume(w, (size_t) used);
	}
}

/* ---- the socket ----------------------------------------------------------------------------------------------------- */

static bool feed(struct ws *w, const uint8_t *data, size_t n)
{
	if (w->in_len + n > CIUKI_JS_WS_MESSAGE + 2 * MAX_FRAME_HEADER + CIUKI_JS_WS_HEADERS)
		return false;
	if (!grow(&w->in, &w->in_cap, w->in_len + n)) return false;
	memcpy(w->in + w->in_len, data, n);
	w->in_len += n;
	return true;
}

static void transport_closed(struct ws *w)
{
	if (w->state == S_DONE) return;
	if (w->close_received && w->close_sent) {
		finish(w, w->close_code, w->close_reason, true);
	} else {
		w->failed = true;
		finish(w, 1006, "", false);
	}
}

/* kept out of line: its 2 KiB read buffer must not add to the frame of step() (4 KiB limit on the target) */
__attribute__((noinline)) static void pump(struct ws *w)
{
	size_t budget = IO_BUDGET;
	if (w->tls) {
		int rounds;
		for (rounds = 0; rounds < 8 && w->state != S_DONE; rounds++) {
			enum ciuki_tls_error e = ciuki_tls_pump(w->tls, w->fd, &budget, &w->transmitted);
			size_t bytes;
			unsigned char *outp;
			const unsigned char *in;
			bool progress = false;
			if (e == CIUKI_TLS_EOF) { process_input(w); transport_closed(w); return; }
			if (e) { w->failed = true; finish(w, 1006, "", false); return; }
			outp = ciuki_tls_write(w->tls, &bytes);
			if (outp && bytes && w->out_sent < w->out_len) {
				size_t count = w->out_len - w->out_sent;
				if (count > bytes) count = bytes;
				memcpy(outp, w->out + w->out_sent, count);
				w->out_sent += count;
				ciuki_tls_write_ack(w->tls, count);
				ciuki_tls_flush(w->tls);
				progress = true;
			}
			in = ciuki_tls_read(w->tls, &bytes);
			if (in && bytes) {
				bool ok = feed(w, in, bytes);
				ciuki_tls_read_ack(w->tls, bytes);
				if (!ok) { fail(w, 1009); return; }
				process_input(w);
				progress = true;
			}
			if (!progress || !budget) break;
		}
	} else {
		uint8_t buffer[2048];
		while (w->out_sent < w->out_len && budget) {
			size_t count = w->out_len - w->out_sent;
			ssize_t r;
			if (count > budget) count = budget;
			r = send(w->fd, w->out + w->out_sent, count, MSG_NOSIGNAL);
			if (r > 0) { w->out_sent += (size_t) r; budget -= (size_t) r; }
			else if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) { w->failed = true; finish(w, 1006, "", false); return; }
			else break;
		}
		while (budget && w->state != S_DONE) {
			size_t want = budget < sizeof(buffer) ? budget : sizeof(buffer);
			ssize_t r = recv(w->fd, buffer, want, 0);
			if (r > 0) {
				budget -= (size_t) r;
				if (!feed(w, buffer, (size_t) r)) { fail(w, 1009); return; }
				process_input(w);
			} else if (r == 0) {
				process_input(w);
				transport_closed(w);
				return;
			} else if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
				break;
			} else {
				w->failed = true;
				finish(w, 1006, "", false);
				return;
			}
		}
	}
	if (w->out_sent >= w->out_len) {
		w->out_len = w->out_sent = 0;
		w->queued = 0;
	}
	/* a close that both sides have sent ends with the transport (the server closes first by section 7.1.1; after our
	 * frame is written and the peer's frame has arrived there is nothing left to wait for) */
	if (w->state == S_CLOSING && w->close_sent && w->close_received && w->out_sent >= w->out_len)
		finish(w, w->close_code, w->close_reason, true);
}

static void start_connect(struct ws *w)
{
	int flags, r;
	w->fd = socket(AF_INET, SOCK_STREAM, 0);
	if (w->fd < 0) { w->failed = true; finish(w, 1006, "", false); return; }
	flags = fcntl(w->fd, F_GETFL, 0);
	if (flags < 0 || fcntl(w->fd, F_SETFL, flags | O_NONBLOCK) < 0) { w->failed = true; finish(w, 1006, "", false); return; }
	r = connect(w->fd, (struct sockaddr *) &w->addr, sizeof(w->addr));
	if (r < 0 && errno != EINPROGRESS && errno != EAGAIN && errno != EINTR) { w->failed = true; finish(w, 1006, "", false); return; }
	w->state = S_CONNECT;
}

static void queue_request(struct ws *w, const char *cookie, const char *origin)
{
	char *req;
	size_t cap = 1024 + strlen(w->target) + strlen(w->host) + (w->protocols ? strlen(w->protocols) : 0) +
			(cookie ? strlen(cookie) : 0) + strlen(origin);
	int n;
	req = malloc(cap);
	if (!req) { w->failed = true; finish(w, 1006, "", false); return; }
	n = snprintf(req, cap, "GET %s HTTP/1.1\r\nHost: %s", w->target, w->host); /* l10n-ignore: protocol text */
	if (w->port != (w->secure ? 443u : 80u)) n += snprintf(req + n, cap - (size_t) n, ":%u", w->port);
	n += snprintf(req + n, cap - (size_t) n, "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\n" /* l10n-ignore: protocol text */
			"Sec-WebSocket-Version: 13\r\nOrigin: %s\r\n", w->key, origin); /* l10n-ignore: protocol text */
	if (w->protocols && w->protocols[0]) n += snprintf(req + n, cap - (size_t) n, "Sec-WebSocket-Protocol: %s\r\n", w->protocols); /* l10n-ignore: protocol text */
	if (cookie && cookie[0]) n += snprintf(req + n, cap - (size_t) n, "Cookie: %s\r\n", cookie); /* l10n-ignore: protocol text */
	n += snprintf(req + n, cap - (size_t) n, "\r\n");
	if (!out_append(w, req, (size_t) n)) { free(req); w->failed = true; finish(w, 1006, "", false); return; }
	free(req);
}

static void step(struct ws *w)
{
	uint64_t now = now_ms();
	if (w->state == S_DONE) return;
	if (w->kill) { w->failed = true; finish(w, 1006, "", false); return; }
	if (w->state <= S_HANDSHAKE && now - w->started_ms > CIUKI_JS_WS_OPEN_MS) { w->failed = true; finish(w, 1006, "", false); return; }
	if (w->state == S_CLOSING && w->close_sent && now - w->close_ms > CIUKI_JS_WS_CLOSE_MS) { transport_closed(w); return; }
	switch (w->state) {
	case S_DNS: {
		uint32_t addr = 0;
		int error = 0, r = ciuki_dns_result(dns, w->dns_token, &addr, &error);
		if (r == 0) return;
		w->dns_token = 0;
		if (error || !addr) { w->failed = true; finish(w, 1006, "", false); return; }
		w->addr.sin_addr.s_addr = addr;
		start_connect(w);
		return;
	}
	case S_CONNECT: {
		struct pollfd p = { w->fd, POLLOUT, 0 };
		int r = poll(&p, 1, 0), error = 0;
		socklen_t len = sizeof(error);
		if (r == 0) return;
		if (r < 0 && errno != EINTR) { w->failed = true; finish(w, 1006, "", false); return; }
		if (getsockopt(w->fd, SOL_SOCKET, SO_ERROR, &error, &len) != 0 || error) { w->failed = true; finish(w, 1006, "", false); return; }
		w->state = S_HANDSHAKE;
		return;
	}
	default:
		pump(w);
		return;
	}
}

static void tick(void *unused)
{
	struct ws *w, *next;
	(void) unused;
	ticking = false;
	in_tick = true;
	for (w = sockets; w; w = next) {
		next = w->next;
		step(w);
	}
	in_tick = false;
	if (sweep) collect();
	if (sockets && !ticking) {
		ticking = true;
		guit->misc->schedule(TICK_MS, tick, NULL);
	}
}

static unsigned count_owner(void *owner)
{
	unsigned n = 0;
	struct ws *w;
	for (w = sockets; w; w = w->next)
		if (w->owner == owner && w->state != S_DONE) n++;
	return n;
}

static struct ws *find(void *owner, int id)
{
	struct ws *w;
	for (w = sockets; w; w = w->next)
		if (w->owner == owner && w->id == id && w->state != S_DONE) return w;
	return NULL;
}

unsigned ciuki_js_ws_count(void)
{
	unsigned n = 0;
	struct ws *w;
	for (w = sockets; w; w = w->next)
		if (w->state != S_DONE) n++;
	return n;
}

static void serialize_origin(nsurl *u, char *out, size_t size)
{
	enum nsurl_scheme_type st = nsurl_get_scheme_type(u);
	lwc_string *host = nsurl_get_component(u, NSURL_HOST), *port = nsurl_get_component(u, NSURL_PORT);
	unsigned long defport = st == NSURL_SCHEME_HTTPS ? 443 : 80;
	if ((st != NSURL_SCHEME_HTTP && st != NSURL_SCHEME_HTTPS) || host == NULL) {
		snprintf(out, size, "null"); /* l10n-ignore: protocol token */
	} else {
		snprintf(out, size, "%s://%.*s", st == NSURL_SCHEME_HTTPS ? "https" : "http", /* l10n-ignore: protocol token */
				(int) lwc_string_length(host), lwc_string_data(host));
		if (port != NULL && strtoul(lwc_string_data(port), NULL, 10) != defport)
			snprintf(out + strlen(out), size - strlen(out), ":%.*s", (int) lwc_string_length(port), lwc_string_data(port));
	}
	if (host) lwc_string_unref(host);
	if (port) lwc_string_unref(port);
}

int ciuki_js_ws_open(void *owner, struct duk_hthread *ctx, struct nsurl *document, int id, const char *url,
		     const char *protocols, const char **why)
{
	nsurl *target = NULL, *http = NULL;
	struct ws *w;
	lwc_string *host, *port;
	enum nsurl_scheme_type scheme;
	char *path = NULL, origin[200], *cookie = NULL, *httpstr;
	size_t pathlen = 0, hostlen;
	unsigned long portn;
	extern const struct cp_internet_options *ciuki_chrome_internet(void);
	const struct cp_internet_options *options;
	uint8_t rnd[16];

	*why = "The WebSocket connection failed."; /* l10n-ignore: script-visible text, not interface */
	if (!owner || !document || !url || strlen(url) > 4096) return -1;
	if (count_owner(owner) >= CIUKI_JS_WS_PER_WINDOW || ciuki_js_ws_count() >= CIUKI_JS_WS_TOTAL) {
		*why = "Too many WebSocket connections are open."; /* l10n-ignore: script-visible text, not interface */
		return -1;
	}
	if (nsurl_create(url, &target) != NSERROR_OK) return -1;
	scheme = nsurl_get_scheme_type(target);
	host = nsurl_get_component(target, NSURL_HOST);
	port = nsurl_get_component(target, NSURL_PORT);
	if (host == NULL || lwc_string_length(host) == 0 || lwc_string_length(host) >= sizeof(w->host)) {
		if (host) lwc_string_unref(host);
		if (port) lwc_string_unref(port);
		nsurl_unref(target);
		return -1;
	}
	{
		/* ws and wss are not scheme types of the URL library: recognise them by text and map to the http forms */
		const char *s = nsurl_access(target);
		bool wss = !strncasecmp(s, "wss:", 4), ws = !strncasecmp(s, "ws:", 3);
		(void) scheme;
		if (!wss && !ws) {
			lwc_string_unref(host);
			if (port) lwc_string_unref(port);
			nsurl_unref(target);
			*why = "Only ws and wss URLs can be opened."; /* l10n-ignore: script-visible text, not interface */
			return -1;
		}
		portn = port ? strtoul(lwc_string_data(port), NULL, 10) : (wss ? 443ul : 80ul);
		w = calloc(1, sizeof(*w));
		if (!w) {
			lwc_string_unref(host);
			if (port) lwc_string_unref(port);
			nsurl_unref(target);
			return -1;
		}
		w->secure = wss;
		w->detached = true;	/* no event may reach the script before the constructor has returned */
		/* the http(s) twin of the URL, for cookies and the security policy */
		httpstr = malloc(strlen(s) + 8);
		if (httpstr) {
			snprintf(httpstr, strlen(s) + 8, "%s%s", wss ? "https" : "http", s + (wss ? 3 : 2)); /* l10n-ignore: protocol token */
			if (nsurl_create(httpstr, &http) != NSERROR_OK) http = NULL;
			free(httpstr);
		}
	}
	hostlen = lwc_string_length(host);
	memcpy(w->host, lwc_string_data(host), hostlen);
	w->host[hostlen] = 0;
	lwc_string_unref(host);
	if (port) lwc_string_unref(port);
	w->port = (unsigned) portn;
	if (w->port == 0 || w->port > 65535 || w->host[0] == '[') {	/* IPv6 literals: the resolver is IPv4 */
		*why = "This WebSocket address is not supported."; /* l10n-ignore: script-visible text, not interface */
		goto refuse;
	}
	/* Internet Options: content settings and the proxy */
	options = ciuki_chrome_internet();
	if (!internet_allowed(options, w->host, INTERNET_CONTENT)) {
		*why = "This site is blocked by Internet Content settings."; /* l10n-ignore: script-visible text, not interface */
		goto refuse;
	}
	if (nsoption_bool(http_proxy) && !(options->bypass_local && internet_zone(options, w->host) == 1) &&
	    !internet_proxy_exception(options, w->host)) {
		*why = "WebSocket connections through an HTTP proxy are not supported."; /* l10n-ignore: script-visible text, not interface */
		goto refuse;
	}
	if (nsurl_get(target, (nsurl_component) (NSURL_PATH | NSURL_QUERY), &path, &pathlen) != NSERROR_OK || !path || !path[0]) {
		free(path);
		path = strdup("/");
		pathlen = 1;
	}
	w->target = path;
	path = NULL;
	if (protocols && protocols[0]) {
		w->protocols = strdup(protocols);
		if (!w->protocols) goto refuse;
	}
	if (getentropy(rnd, sizeof(rnd)) != 0) {
		*why = "No entropy is available."; /* l10n-ignore: script-visible text, not interface */
		goto refuse;
	}
	b64(rnd, sizeof(rnd), w->key);
	serialize_origin(document, origin, sizeof(origin));
	if (http && internet_allowed(options, w->host, INTERNET_COOKIE))
		cookie = urldb_get_cookie(http, true);
	w->owner = owner;
	w->ctx = ctx;
	w->id = id;
	w->fd = -1;
	w->started_ms = now_ms();
	w->addr.sin_family = AF_INET;
	w->addr.sin_port = htons((uint16_t) w->port);
	queue_request(w, cookie, origin);
	free(cookie);
	if (w->state == S_DONE) goto refuse;
	if (w->secure) {
		size_t count = 0;
		enum ciuki_tls_error err;
		const br_x509_trust_anchor *anchors = ciuki_test_anchors(&count);
		w->tls = ciuki_tls_create(w->host, anchors, count, &err);
		if (!w->tls) {
			*why = "A secure connection could not be set up."; /* l10n-ignore: script-visible text, not interface */
			goto refuse;
		}
	}
	if (http) nsurl_unref(http);
	nsurl_unref(target);
	if (inet_pton(AF_INET, w->host, &w->addr.sin_addr) == 1) {
		start_connect(w);
		if (w->state == S_DONE) {
			*why = "The WebSocket connection failed."; /* l10n-ignore: script-visible text, not interface */
			free_ws(w);
			return -1;
		}
	} else {
		if (!dns) dns = ciuki_dns_create();
		if (!dns || !(w->dns_token = ciuki_dns_submit(dns, w->host))) {
			*why = "Name resolution is unavailable."; /* l10n-ignore: script-visible text, not interface */
			free_ws(w);
			return -1;
		}
		w->state = S_DNS;
	}
	w->detached = false;
	w->next = sockets;
	sockets = w;
	if (!ticking) {
		ticking = true;
		guit->misc->schedule(TICK_MS, tick, NULL);
	}
	return 0;
refuse:
	if (http) nsurl_unref(http);
	nsurl_unref(target);
	free(path);
	if (w->dns_token && dns) ciuki_dns_cancel(dns, w->dns_token);
	ciuki_tls_free(w->tls);
	free_ws(w);
	return -1;
}

int ciuki_js_ws_send(void *owner, int id, int binary, const void *data, size_t length)
{
	struct ws *w = find(owner, id);
	if (!w || w->state != S_OPEN || w->close_sent) return 0;
	if (length > CIUKI_JS_WS_MESSAGE || (w->out_len - w->out_sent) + length + MAX_FRAME_HEADER > CIUKI_JS_WS_MESSAGE) {
		w->kill = true;
		return -1;
	}
	make_frame(w, binary ? 2 : 1, data, length);
	w->queued += length;
	return 0;
}

void ciuki_js_ws_close(void *owner, int id, int code, const char *reason)
{
	struct ws *w = find(owner, id);
	if (!w) return;
	if (w->state == S_OPEN) {
		send_close_frame(w, code ? (unsigned) code : 0, reason);
		w->state = S_CLOSING;
	} else if (w->state < S_OPEN) {
		/* section 7.1.7 / HTML 9.3.1: closing while connecting fails the connection (the events follow at the next tick) */
		w->kill = true;
	}
}

double ciuki_js_ws_buffered(void *owner, int id)
{
	struct ws *w = find(owner, id);
	return w ? (double) w->queued : 0.0;
}

void ciuki_js_ws_cancel(void *owner)
{
	struct ws *w;
	for (w = sockets; w; w = w->next)
		if (w->owner == owner && w->state != S_DONE) {
			w->detached = true;
			drop(w);
		}
	if (!in_tick && sweep) collect();
}
