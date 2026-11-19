/* SPDX-License-Identifier: GPL-2.0-only
 * fx-browser2-js: fetch() network side. See js_fetch.h for the policy. */
#include "js_fetch.h"
#include "duk_qjs.h"
#include "content/fetch.h"
#include "utils/nsurl.h"
#include "utils/errors.h"
#include "netsurf/misc.h"
#include "desktop/gui_internal.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define MAX_HEADER_LINES 32u
#define MAX_URL 4096u
#define MAX_REQUEST_BODY 65536u
#define MAX_TOTAL (8u * 1024u * 1024u)

struct jsfetch {
	struct jsfetch *next;
	void *owner;
	duk_context *ctx;
	struct fetch *fetch;
	nsurl *document, *url;
	int id;
	unsigned redirects;
	bool in_start, finished_in_start, scheduled;
	int result;		/* 0 running, 1 delivered ok, -1 failed */
	const char *failure;	/* static text when failed */
	char *post;		/* request body or NULL (post_length bytes and a NUL) */
	size_t post_length;
	char **hdr;		/* "Name: value" lines, NULL terminated */
	unsigned nhdr;
	uint8_t *body;
	size_t length, cap;
	char *head;
	size_t head_length, head_cap;
	long status;
	/* fx-browser2-js: Fetch standard request attributes (https://fetch.spec.whatwg.org/#concept-request) */
	int mode;		/* MODE_* */
	int cred;		/* CRED_* credentials mode */
	int taint;		/* TAINT_* response tainting */
	int stage;		/* STAGE_* */
	bool tainted_origin;	/* request's tainted origin flag: Origin: null from now on */
	bool preflighted;	/* a preflight answered for this request */
	char origin[160];	/* serialized origin of the document, "null" when opaque */
	char *unsafe;		/* CORS-unsafe request-header names, sorted, lower case, comma separated */
	bool need_preflight;
	/* Fetch request redirect mode (https://fetch.spec.whatwg.org/#concept-request-redirect-mode) */
	int redirect;		/* REDIRECT_* */
	bool opaque_redirect;	/* answered with an opaque-redirect filtered response */
};

enum { MODE_CORS, MODE_SAME_ORIGIN, MODE_NO_CORS };
enum { CRED_OMIT, CRED_SAME_ORIGIN, CRED_INCLUDE };
enum { TAINT_BASIC, TAINT_CORS, TAINT_OPAQUE };
enum { STAGE_ACTUAL, STAGE_PREFLIGHT };
enum { REDIRECT_FOLLOW, REDIRECT_ERROR, REDIRECT_MANUAL };

static struct jsfetch *requests;
static size_t total_bytes;

static void release(struct jsfetch *j)
{
	struct jsfetch **p;
	for (p = &requests; *p; p = &(*p)->next)
		if (*p == j) { *p = j->next; break; }
	total_bytes -= j->cap + j->head_cap;
	if (j->url) nsurl_unref(j->url);
	if (j->document) nsurl_unref(j->document);
	for (unsigned i = 0; i < j->nhdr; i++) free(j->hdr[i]);
	free(j->hdr);
	free(j->post);
	free(j->body);
	free(j->head);
	free(j->unsafe);
	free(j);
}

static bool same_origin(nsurl *a, nsurl *b)
{
	lwc_string *ha = nsurl_get_component(a, NSURL_HOST), *hb = nsurl_get_component(b, NSURL_HOST);
	lwc_string *pa = nsurl_get_component(a, NSURL_PORT), *pb = nsurl_get_component(b, NSURL_PORT);
	enum nsurl_scheme_type sa = nsurl_get_scheme_type(a), sb = nsurl_get_scheme_type(b);
	bool match = false, same;
	if (ha && hb)
		(void) lwc_string_caseless_isequal(ha, hb, &match);
	same = ha && hb && sa == sb && match;
	unsigned long na = sa == NSURL_SCHEME_HTTPS ? 443 : 80, nb = na;

	if (same && pa) na = strtoul(lwc_string_data(pa), NULL, 10);
	if (same && pb) nb = strtoul(lwc_string_data(pb), NULL, 10);
	if (ha) lwc_string_unref(ha);
	if (hb) lwc_string_unref(hb);
	if (pa) lwc_string_unref(pa);
	if (pb) lwc_string_unref(pb);
	return same && na == nb;
}

static bool is_web(nsurl *u)
{
	enum nsurl_scheme_type s = nsurl_get_scheme_type(u);
	return (s == NSURL_SCHEME_HTTP || s == NSURL_SCHEME_HTTPS) && nsurl_has_component(u, NSURL_HOST);
}

/* Fetch spec "forbidden request-header name": the browser owns these. */
static bool forbidden(const char *line, size_t n)
{
	static const char *const names[] = {
		"accept-charset", "accept-encoding", "access-control-request-headers", "access-control-request-method",
		"connection", "content-length", "cookie", "cookie2", "date", "dnt", "expect", "host", "keep-alive",
		"origin", "referer", "set-cookie", "te", "trailer", "transfer-encoding", "upgrade", "via",
		"user-agent", "proxy-authorization", "authorization-ciuki", "x-ciuki-credentials", "x-ciuki-method", NULL
	};
	for (unsigned i = 0; names[i]; i++) {
		size_t l = strlen(names[i]);
		if (n == l && !strncasecmp(line, names[i], l))
			return true;
	}
	return n >= 6 && (!strncasecmp(line, "proxy-", 6) || !strncasecmp(line, "sec-", 4));
}

static bool token_char(unsigned char c)
{
	return isalnum(c) || strchr("!#$%&'*+-.^_`|~", c) != NULL;
}

/* ---- Fetch standard: origins, CORS check, CORS-preflight and its cache ---------------------------------------
 * https://fetch.spec.whatwg.org/#http-cors-protocol (CORS check, CORS-safelisted request headers, CORS-preflight
 * fetch, CORS-preflight cache), https://html.spec.whatwg.org/multipage/browsers.html#origin (serialization: an
 * opaque origin, e.g. a file: document, is "null"). */

/* Serialize the origin of a web URL ("scheme://host[:port]", default port omitted); "null" for anything else. */
static void serialize_origin(nsurl *u, char *out, size_t size)
{
	lwc_string *host, *port;
	enum nsurl_scheme_type st = nsurl_get_scheme_type(u);
	unsigned long defport = st == NSURL_SCHEME_HTTPS ? 443 : 80;

	snprintf(out, size, "null"); /* l10n-ignore: protocol token */
	if (!is_web(u))
		return;
	host = nsurl_get_component(u, NSURL_HOST);
	port = nsurl_get_component(u, NSURL_PORT);
	if (host) {
		char name[130];
		size_t n = lwc_string_length(host);
		if (n < sizeof(name)) {
			for (size_t i = 0; i < n; i++)
				name[i] = (char) tolower((unsigned char) lwc_string_data(host)[i]);
			name[n] = 0;
			if (port && strtoul(lwc_string_data(port), NULL, 10) != defport)
				snprintf(out, size, "%s://%s:%lu", st == NSURL_SCHEME_HTTPS ? "https" : "http", name, /* l10n-ignore: protocol token */
						strtoul(lwc_string_data(port), NULL, 10));
			else
				snprintf(out, size, "%s://%s", st == NSURL_SCHEME_HTTPS ? "https" : "http", name); /* l10n-ignore: protocol token */
		}
		lwc_string_unref(host);
	}
	if (port) lwc_string_unref(port);
}

/* Value of response header `name` in the collected header text (several lines are joined with ", " as the
 * Headers object does); NULL when absent. The result is malloc'ed. */
static char *head_value(const char *head, size_t length, const char *name)
{
	size_t nl = strlen(name), used = 0;
	char *out = NULL;
	const char *p = head, *end = head + length;

	while (p < end) {
		const char *eol = memchr(p, '\n', (size_t) (end - p));
		const char *stop = eol ? eol : end, *v;
		if ((size_t) (stop - p) > nl && !strncasecmp(p, name, nl) && p[nl] == ':') {
			v = p + nl + 1;
			while (v < stop && (*v == ' ' || *v == '\t')) v++;
			while (stop > v && (stop[-1] == '\r' || stop[-1] == ' ' || stop[-1] == '\t')) stop--;
			size_t n = (size_t) (stop - v);
			char *grown = realloc(out, used + n + 3);
			if (!grown) { free(out); return NULL; }
			out = grown;
			if (used) { memcpy(out + used, ", ", 2); used += 2; }
			memcpy(out + used, v, n);
			used += n;
			out[used] = 0;
		}
		p = eol ? eol + 1 : end;
	}
	return out;
}

/* Is `token` one of the comma separated list items (case-insensitively unless `exact`)? */
static bool list_has(const char *list, const char *token, bool exact)
{
	size_t tl = strlen(token);

	while (list && *list) {
		const char *comma = strchr(list, ','), *a = list, *b = comma ? comma : list + strlen(list);
		while (a < b && (*a == ' ' || *a == '\t')) a++;
		while (b > a && (b[-1] == ' ' || b[-1] == '\t')) b--;
		if ((size_t) (b - a) == tl && (exact ? !strncmp(a, token, tl) : !strncasecmp(a, token, tl)))
			return true;
		list = comma ? comma + 1 : NULL;
	}
	return false;
}

/* The Fetch "CORS check" (section 4.9 of the standard): Access-Control-Allow-Origin names the request's origin
 * (or "*" when credentials are not included) and, with credentials included, Access-Control-Allow-Credentials is
 * "true". */
static bool cors_check(const struct jsfetch *j, const char *head, size_t length)
{
	char *acao = head_value(head, length, "access-control-allow-origin");
	bool ok = false;

	if (acao && !strchr(acao, ',')) {
		if (j->cred != CRED_INCLUDE && !strcmp(acao, "*"))
			ok = true;
		else if (!strcmp(acao, j->tainted_origin ? "null" : j->origin)) { /* l10n-ignore: protocol token */
			if (j->cred != CRED_INCLUDE)
				ok = true;
			else {
				char *acac = head_value(head, length, "access-control-allow-credentials");
				ok = acac && !strcmp(acac, "true"); /* l10n-ignore: protocol token */
				free(acac);
			}
		}
	}
	free(acao);
	return ok;
}

/* CORS-unsafe request-header bytes (Fetch section 2.2.2). */
static bool unsafe_byte(unsigned char c)
{
	return (c < 0x20 && c != '\t') || c == 0x7f || strchr("\"():<>?@[\\]{}", c) != NULL;
}

/* CORS-safelisted request-header (name, value) pairs, Fetch section 2.2.2. */
static bool safelisted_header(const char *name, size_t nlen, const char *value)
{
	size_t vlen = strlen(value);

	if (vlen > 128)
		return false;
	if (nlen == 6 && !strncasecmp(name, "accept", 6)) {
		for (size_t i = 0; i < vlen; i++)
			if (unsafe_byte((unsigned char) value[i]))
				return false;
		return true;
	}
	if ((nlen == 15 && !strncasecmp(name, "accept-language", 15)) ||
			(nlen == 16 && !strncasecmp(name, "content-language", 16)))
		return strspn(value, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz *,-.;=") == vlen; /* l10n-ignore: protocol character set */
	if (nlen == 12 && !strncasecmp(name, "content-type", 12)) {
		const char *semi = strchr(value, ';');
		size_t n = semi ? (size_t) (semi - value) : vlen;
		for (size_t i = 0; i < vlen; i++)
			if (unsafe_byte((unsigned char) value[i]))
				return false;
		while (n && (value[n - 1] == ' ' || value[n - 1] == '\t')) n--;
		return (n == 33 && !strncasecmp(value, "application/x-www-form-urlencoded", 33)) ||
		       (n == 19 && !strncasecmp(value, "multipart/form-data", 19)) ||
		       (n == 10 && !strncasecmp(value, "text/plain", 10));
	}
	return false;
}

/* Fill j->unsafe (sorted names of the request headers that are not CORS-safelisted) and j->need_preflight. */
static void classify_request(struct jsfetch *j)
{
	char *names[MAX_HEADER_LINES + 1];
	unsigned count = 0;
	size_t total = 1;

	free(j->unsafe);
	j->unsafe = NULL;
	for (unsigned i = 0; i < j->nhdr; i++) {
		const char *colon = strchr(j->hdr[i], ':'), *v;
		size_t nl;
		if (!colon)
			continue;
		nl = (size_t) (colon - j->hdr[i]);
		v = colon + 1;
		while (*v == ' ' || *v == '\t') v++;
		if (!j->post && nl == 12 && !strncasecmp(j->hdr[i], "content-type", 12))
			continue;	/* a GET never sends one */
		if (safelisted_header(j->hdr[i], nl, v))
			continue;
		names[count] = malloc(nl + 1);
		if (!names[count])
			break;
		for (size_t k = 0; k < nl; k++)
			names[count][k] = (char) tolower((unsigned char) j->hdr[i][k]);
		names[count][nl] = 0;
		total += nl + 1;
		count++;
	}
	for (unsigned a = 1; a < count; a++)	/* sorted, byte-wise (Fetch: "sort and combine") */
		for (unsigned b = a; b > 0 && strcmp(names[b - 1], names[b]) > 0; b--) {
			char *t = names[b]; names[b] = names[b - 1]; names[b - 1] = t;
		}
	if (count) {
		j->unsafe = malloc(total);
		if (j->unsafe) {
			j->unsafe[0] = 0;
			for (unsigned i = 0; i < count; i++) {
				if (i) strcat(j->unsafe, ",");
				strcat(j->unsafe, names[i]);
			}
		}
	}
	for (unsigned i = 0; i < count; i++)
		free(names[i]);
	/* A preflight is needed for a non-safelisted method (only GET and POST are supported, both safelisted)
	 * or when any header is unsafe. */
	j->need_preflight = j->unsafe != NULL;
}

/* CORS-preflight cache (Fetch section 4.8.?): entries keyed by origin, URL and credentials mode.  Bounded to 32
 * entries; max-age defaults to 5 s and is capped at 600 s. */
#define PF_ENTRIES 32u
#define PF_TEXT 1024u
struct pf_entry {
	bool used, cred;
	char origin[160];
	char url[MAX_URL + 1];
	time_t expiry;
	char methods[PF_TEXT], headers[PF_TEXT];
};
static struct pf_entry pf_cache[PF_ENTRIES];
static unsigned pf_next;

static bool pf_permits(const struct jsfetch *j)
{
	time_t now = time(NULL);
	const char *origin = j->tainted_origin ? "null" : j->origin; /* l10n-ignore: protocol token */

	for (unsigned i = 0; i < PF_ENTRIES; i++) {
		struct pf_entry *e = &pf_cache[i];
		if (!e->used || e->expiry < now || e->cred != (j->cred == CRED_INCLUDE) || strcmp(e->origin, origin) ||
				strcmp(e->url, nsurl_access(j->url)))
			continue;
		if (j->unsafe) {
			char *copy = strdup(j->unsafe), *save = NULL, *tok;
			bool all = copy != NULL;
			for (tok = copy ? strtok_r(copy, ",", &save) : NULL; tok; tok = strtok_r(NULL, ",", &save))
				if (!list_has(e->headers, tok, false) && !(e->headers[0] == '*' && e->headers[1] == 0 && j->cred != CRED_INCLUDE && strcmp(tok, "authorization"))) { all = false; break; }
			free(copy);
			if (!all)
				continue;
		}
		return true;
	}
	return false;
}

static void pf_store(const struct jsfetch *j, const char *methods, const char *headers, long age)
{
	struct pf_entry *e = NULL;

	for (unsigned i = 0; i < PF_ENTRIES; i++)	/* refresh an existing entry first */
		if (pf_cache[i].used && pf_cache[i].cred == (j->cred == CRED_INCLUDE) &&
				!strcmp(pf_cache[i].origin, j->tainted_origin ? "null" : j->origin) && /* l10n-ignore: protocol token */
				!strcmp(pf_cache[i].url, nsurl_access(j->url)))
			e = &pf_cache[i];
	if (!e) {
		e = &pf_cache[pf_next++ % PF_ENTRIES];
	}
	if (age <= 0)
		return;
	e->used = true;
	e->cred = j->cred == CRED_INCLUDE;
	snprintf(e->origin, sizeof(e->origin), "%s", j->tainted_origin ? "null" : j->origin); /* l10n-ignore: protocol token */
	snprintf(e->url, sizeof(e->url), "%s", nsurl_access(j->url));
	snprintf(e->methods, sizeof(e->methods), "%s", methods ? methods : "");
	snprintf(e->headers, sizeof(e->headers), "%s", headers ? headers : "");
	e->expiry = time(NULL) + (age > 600 ? 600 : age);
}

/* The response of the preflight is in j->head / j->status; true when the actual request may go. */
static bool preflight_ok(struct jsfetch *j, const char **why)
{
	char *methods = head_value(j->head ? j->head : "", j->head_length, "access-control-allow-methods");
	char *allowed = head_value(j->head ? j->head : "", j->head_length, "access-control-allow-headers");
	char *age_text = head_value(j->head ? j->head : "", j->head_length, "access-control-max-age");
	long age = 5;
	bool ok = false, wildcard_ok = j->cred != CRED_INCLUDE;

	*why = "CORS preflight request did not succeed."; /* l10n-ignore: script-visible text, not interface */
	if (j->status < 200 || j->status > 299 || !cors_check(j, j->head ? j->head : "", j->head_length)) {
		*why = "CORS preflight request was rejected by the server."; /* l10n-ignore: script-visible text, not interface */
		goto out;
	}
	/* The actual method is GET or POST, both CORS-safelisted, so Access-Control-Allow-Methods is not required. */
	if (j->unsafe) {
		char *copy = strdup(j->unsafe), *save = NULL, *tok;
		bool all = copy != NULL;
		bool star = allowed && wildcard_ok && !strcmp(allowed, "*");
		for (tok = copy ? strtok_r(copy, ",", &save) : NULL; tok; tok = strtok_r(NULL, ",", &save))
			if (!list_has(allowed, tok, false) && !(star && strcmp(tok, "authorization"))) { all = false; break; }
		free(copy);
		if (!all) {
			*why = "CORS preflight: a request header is not allowed by Access-Control-Allow-Headers."; /* l10n-ignore: script-visible text, not interface */
			goto out;
		}
	}
	if (age_text) {
		char *end;
		long v = strtol(age_text, &end, 10);
		if (end != age_text && *end == 0)
			age = v;
	}
	pf_store(j, methods, allowed, age);
	ok = true;
out:
	free(methods);
	free(allowed);
	free(age_text);
	return ok;
}

/* The CORS-safelisted response-header names and Access-Control-Expose-Headers (Fetch "CORS-exposed header-name list")
 * filter what a CORS response shows the page. */
static void filter_cors_headers(struct jsfetch *j)
{
	static const char *const safe[] = { "cache-control", "content-language", "content-length", "content-type",
		"expires", "last-modified", "pragma", NULL };
	char *expose = j->head ? head_value(j->head, j->head_length, "access-control-expose-headers") : NULL;
	bool star = expose && j->cred != CRED_INCLUDE && !strcmp(expose, "*");
	char *out = j->head ? malloc(j->head_length + 1) : NULL;
	size_t used = 0;
	const char *p = j->head, *end = j->head ? j->head + j->head_length : NULL;

	if (!out) { free(expose); return; }
	while (p && p < end) {
		const char *eol = memchr(p, '\n', (size_t) (end - p)), *stop = eol ? eol + 1 : end;
		const char *colon = memchr(p, ':', (size_t) (stop - p));
		bool keep = false;
		if (colon) {
			size_t nl = (size_t) (colon - p);
			char name[64];
			if (nl < sizeof(name)) {
				for (size_t i = 0; i < nl; i++) name[i] = (char) tolower((unsigned char) p[i]);
				name[nl] = 0;
				for (unsigned i = 0; safe[i]; i++)
					if (!strcmp(safe[i], name)) keep = true;
				if (expose && (star || list_has(expose, name, false)))
					keep = true;
			}
		}
		if (keep) { memcpy(out + used, p, (size_t) (stop - p)); used += (size_t) (stop - p); }
		p = stop;
	}
	out[used] = 0;
	memcpy(j->head, out, used + 1);
	j->head_length = used;
	free(out);
	free(expose);
}

static void deliver(struct jsfetch *j)
{
	duk_context *ctx = j->ctx;
	bool ok = j->result > 0;
	bool opaque = ok && j->taint == TAINT_OPAQUE;
	bool redirect = ok && j->opaque_redirect;	/* Fetch "opaque-redirect filtered response": status 0, no headers, no body */
	const char *final = opaque ? "" : nsurl_access(j->url);
	const char *type = redirect ? "opaqueredirect" : j->taint == TAINT_CORS ? "cors" : opaque ? "opaque" : "basic"; /* l10n-ignore: Fetch Response.type values */

	duk_push_global_object(ctx);
	duk_get_prop_string(ctx, -1, CIUKI_JS_FETCH_HANDLER);
	duk_push_int(ctx, j->id);
	duk_push_boolean(ctx, ok);
	/* An opaque response (mode no-cors, cross-origin) shows the page nothing: status 0, no headers, no body. */
	duk_push_int(ctx, opaque || redirect ? 0 : (duk_int_t) j->status);
	duk_push_string(ctx, final);
	duk_push_lstring(ctx, j->head && !opaque && !redirect ? j->head : "", opaque || redirect ? 0 : j->head_length);
	if (ok) {
		size_t n = opaque || redirect ? 0 : j->length;
		uint8_t *p = duk_push_buffer(ctx, n, 0);
		if (n) memcpy(p, j->body, n);
	} else {
		duk_push_string(ctx, j->failure ? j->failure : "NetworkError when attempting to fetch resource."); /* l10n-ignore: script-visible text, not interface */
	}
	duk_push_boolean(ctx, j->redirects != 0);
	duk_push_string(ctx, type);
	(void) duk_pcall(ctx, 8);
	duk_pop_2(ctx);
}

static void finish(struct jsfetch *j, int result, const char *why)
{
	if (j->result)
		return;
	j->result = result;
	j->failure = why;
	if (j->fetch)
		j->status = fetch_http_code(j->fetch);
	if (j->in_start) {
		j->finished_in_start = true;
		if (result > 0) {	/* a response with no status: the fetcher failed before it started */
			j->result = -1;
			j->failure = "NetworkError when attempting to fetch resource."; /* l10n-ignore: script-visible text, not interface */
		}
		return;
	}
	deliver(j);
	j->fetch = NULL;
	release(j);
}

static bool grow(char **buf, size_t *length, size_t *cap, size_t more, size_t limit)
{
	if (*length + more > limit)
		return false;
	if (*length + more + 1 > *cap) {
		size_t want = (*cap ? *cap * 2 : 1024);
		char *n;
		while (want < *length + more + 1) want *= 2;
		if (want > limit + 1) want = limit + 1;
		if (total_bytes + (want - *cap) > MAX_TOTAL)
			return false;
		n = realloc(*buf, want);
		if (!n) return false;
		total_bytes += want - *cap;
		*buf = n;
		*cap = want;
	}
	return true;
}

static nserror start_fetch(struct jsfetch *j);

/* A failure the script's limits decide (not the network's end of the request): the fetch is still
 * running, so stop it first. fetch_abort() guarantees no further callback, which is what makes
 * releasing the request safe (llcache does the same when it drops an object). */
static void fail_running(struct jsfetch *j, const char *why)
{
	if (j->fetch)
		fetch_abort(j->fetch);
	j->fetch = NULL;
	finish(j, -1, why);
}

static void restart(void *p)
{
	struct jsfetch *j = p;
	nserror e;

	j->scheduled = false;
	if (!j->result) {	/* a redirect: start the next request; otherwise an early failure is answered now */
		j->in_start = true;
		e = start_fetch(j);
		j->in_start = false;
		if (e != NSERROR_OK && !j->result)
			j->result = -1, j->failure = "NetworkError when attempting to fetch resource."; /* l10n-ignore: script-visible text, not interface */
		if (j->finished_in_start)
			j->finished_in_start = false;
	}
	if (j->result) {
		deliver(j);
		j->fetch = NULL;
		release(j);
	}
}

/* Forget the response collected so far (before a redirect hop or the actual request after a preflight). */
static void reset_response(struct jsfetch *j)
{
	total_bytes -= j->cap + j->head_cap;
	free(j->body);
	j->body = NULL;
	j->length = j->cap = 0;
	free(j->head);
	j->head = NULL;
	j->head_length = j->head_cap = 0;
	j->fetch = NULL;
	if (!j->scheduled) {
		j->scheduled = true;
		guit->misc->schedule(0, restart, j);
	}
}

static void callback(const fetch_msg *m, void *p)
{
	struct jsfetch *j = p;

	if (j->result)
		return;
	switch (m->type) {
	case FETCH_HEADER: {
		const char *line = (const char *) m->data.header_or_data.buf;
		size_t n = m->data.header_or_data.len;
		if (n >= 11 && !strncasecmp(line, "set-cookie", 10))
			break;	/* Fetch: Set-Cookie is not exposed to scripts */
		if (!grow(&j->head, &j->head_length, &j->head_cap, n, CIUKI_JS_FETCH_HEADERS)) {
			fail_running(j, "The response headers are too large."); /* l10n-ignore: script-visible text, not interface */
			break;
		}
		memcpy(j->head + j->head_length, line, n);
		j->head_length += n;
		j->head[j->head_length] = 0;
		break;
	}
	case FETCH_DATA:
		if (!grow((char **) &j->body, &j->length, &j->cap, m->data.header_or_data.len, CIUKI_JS_FETCH_BODY)) {
			fail_running(j, "The response is too large."); /* l10n-ignore: script-visible text, not interface */
			break;
		}
		memcpy(j->body + j->length, m->data.header_or_data.buf, m->data.header_or_data.len);
		j->length += m->data.header_or_data.len;
		break;
	case FETCH_FINISHED:
		if (j->stage == STAGE_PREFLIGHT) {
			const char *why = NULL;
			j->status = fetch_http_code(j->fetch);
			if (!preflight_ok(j, &why)) {
				finish(j, -1, why);
				break;
			}
			j->stage = STAGE_ACTUAL;
			j->preflighted = true;
			reset_response(j);
			break;
		}
		if (j->taint == TAINT_CORS) {
			/* Fetch, main fetch: a CORS response must pass the CORS check; only the CORS-safelisted and the
			 * exposed headers reach the page. */
			if (!cors_check(j, j->head ? j->head : "", j->head_length)) {
				finish(j, -1, "CORS request did not succeed: the server's Access-Control-Allow-Origin does not allow this origin."); /* l10n-ignore: script-visible text, not interface */
				break;
			}
			filter_cors_headers(j);
		}
		finish(j, 1, NULL);
		break;
	case FETCH_REDIRECT: {
		nsurl *to = NULL;
		if (j->stage == STAGE_ACTUAL && j->redirect == REDIRECT_ERROR) {
			/* Fetch HTTP-redirect fetch step 4: redirect mode "error" */
			fail_running(j, "A redirect was received and the request's redirect mode is error."); /* l10n-ignore: script-visible text, not interface */
			break;
		}
		if (j->stage == STAGE_ACTUAL && j->redirect == REDIRECT_MANUAL) {
			/* step 5: redirect mode "manual" answers with the opaque-redirect filtered response (the CORS check
			 * does not apply to it) and does not follow the Location */
			if (j->fetch)
				fetch_abort(j->fetch);
			j->fetch = NULL;
			j->opaque_redirect = true;
			j->taint = TAINT_BASIC;
			finish(j, 1, NULL);
			break;
		}
		if (++j->redirects > CIUKI_JS_FETCH_MAX_REDIRECTS) {
			finish(j, -1, "Too many redirects."); /* l10n-ignore: script-visible text, not interface */
			break;
		}
		if (j->stage == STAGE_PREFLIGHT) {
			finish(j, -1, "A CORS preflight request must not be redirected."); /* l10n-ignore: script-visible text, not interface */
			break;
		}
		if (j->taint == TAINT_CORS && !cors_check(j, j->head ? j->head : "", j->head_length)) {
			finish(j, -1, "CORS request did not succeed: a redirect response does not allow this origin."); /* l10n-ignore: script-visible text, not interface */
			break;
		}
		if (nsurl_join(j->url, m->data.redirect, &to) != NSERROR_OK || !is_web(to)) {
			if (to) nsurl_unref(to);
			finish(j, -1, "Redirect to a URL that cannot be fetched."); /* l10n-ignore: script-visible text, not interface */
			break;
		}
		{
			bool cross_to = !same_origin(to, j->document);
			if (cross_to && j->mode == MODE_SAME_ORIGIN) {
				nsurl_unref(to);
				finish(j, -1, "Redirect to another origin is blocked."); /* l10n-ignore: script-visible text, not interface */
				break;
			}
			if (j->mode == MODE_CORS && (j->preflighted ||
					nsurl_has_component(to, NSURL_USERNAME) || nsurl_has_component(to, NSURL_PASSWORD)) && cross_to) {
				nsurl_unref(to);
				finish(j, -1, "A cross-origin redirect is not allowed after a CORS preflight or with credentials in the URL."); /* l10n-ignore: script-visible text, not interface */
				break;
			}
			if (cross_to) {
				if (j->mode == MODE_CORS)
					j->taint = TAINT_CORS;
				else if (j->mode == MODE_NO_CORS)
					j->taint = TAINT_OPAQUE;
				/* Fetch HTTP-redirect fetch: a redirect from one foreign origin to another taints the origin. */
				if (!same_origin(j->url, j->document))
					j->tainted_origin = true;
			}
		}
		nsurl_unref(j->url);
		j->url = to;
		free(j->post);		/* 301/302/303 turn a POST into a GET */
		j->post = NULL;
		reset_response(j);
		break;
	}
	case FETCH_NOTMODIFIED:
		finish(j, -1, "NetworkError when attempting to fetch resource."); /* l10n-ignore: script-visible text, not interface */
		break;
	case FETCH_AUTH:
		finish(j, -1, "The server asks for credentials."); /* l10n-ignore: script-visible text, not interface */
		break;
	case FETCH_ERROR:
	case FETCH_TIMEDOUT:
	case FETCH_CERT_ERR:
		finish(j, -1, "NetworkError when attempting to fetch resource."); /* l10n-ignore: script-visible text, not interface */
		break;
	default:
		break;
	}
}

static nserror start_fetch(struct jsfetch *j)
{
	const char **list = calloc(j->nhdr + 8, sizeof(*list));
	nserror e;
	char *refer = NULL, *origin = NULL, *req_method = NULL, *req_headers = NULL;
	size_t n = 0;
	bool preflight = j->stage == STAGE_PREFLIGHT;
	bool cross = !same_origin(j->url, j->document);
	/* Fetch: credentials are sent when the mode is include, or same-origin and the URL is same-origin. */
	bool omit = j->cred == CRED_OMIT || (j->cred == CRED_SAME_ORIGIN && cross) || preflight;
	const char *serialized = j->tainted_origin ? "null" : j->origin; /* l10n-ignore: protocol token */
	char body_line[48];

	if (!list)
		return NSERROR_NOMEM;
	if (!preflight)
		for (unsigned i = 0; i < j->nhdr; i++)
			if (j->post || strncasecmp(j->hdr[i], "content-type:", 13))
				list[n++] = j->hdr[i];
	{
		/* Referer: the document without its fragment; Origin when the response tainting is cors or on a POST
		 * (Fetch 4.1, main fetch / "append a request Origin header"); a preflight always carries it. */
		nsurl *plain = NULL;
		if (nsurl_defragment(j->document, &plain) == NSERROR_OK) {
			size_t l = strlen(nsurl_access(plain)) + 10;
			refer = malloc(l);
			if (refer) {
				snprintf(refer, l, "Referer: %s", nsurl_access(plain)); /* l10n-ignore: script-visible text, not interface */
				list[n++] = refer;
			}
			nsurl_unref(plain);
		}
		if (preflight || j->taint == TAINT_CORS || j->post) {
			origin = malloc(strlen(serialized) + 10);
			if (origin) {
				sprintf(origin, "Origin: %s", serialized); /* l10n-ignore: protocol token */
				list[n++] = origin;
			}
		}
	}
	if (preflight) {
		req_method = strdup(j->post ? "Access-Control-Request-Method: POST" : "Access-Control-Request-Method: GET"); /* l10n-ignore: protocol token */
		if (req_method)
			list[n++] = req_method;
		if (j->unsafe && (req_headers = malloc(strlen(j->unsafe) + 40))) {
			sprintf(req_headers, "Access-Control-Request-Headers: %s", j->unsafe); /* l10n-ignore: protocol token */
			list[n++] = req_headers;
		}
		list[n++] = "X-Ciuki-Method: OPTIONS"; /* l10n-ignore: private line consumed by fetch_ciuki.c */
	}
	if (omit)
		list[n++] = "X-Ciuki-Credentials: omit"; /* l10n-ignore: private line consumed by fetch_ciuki.c */
	if (!preflight && j->post && j->post_length) {
		/* the body is bytes, not a URL-encoded string: fetch_ciuki.c sends exactly this many (NULs included) */
		snprintf(body_line, sizeof(body_line), "X-Ciuki-Body-Length: %zu", j->post_length); /* l10n-ignore: private line consumed by fetch_ciuki.c */
		list[n++] = body_line;
	}
	list[n] = NULL;
	e = fetch_start(j->url, j->document, callback, j, false, preflight ? NULL : j->post, NULL, true, false, list, &j->fetch);
	free(list);
	free(refer);
	free(origin);
	free(req_method);
	free(req_headers);
	return e;
}

static unsigned count_owner(void *owner)
{
	unsigned n = 0;
	for (struct jsfetch *j = requests; j; j = j->next)
		if (j->owner == owner) n++;
	return n;
}

int ciuki_js_fetch_start(void *owner, struct duk_hthread *ctx, struct nsurl *document, int id,
			 const char *url, const char *method, const char *headers,
			 const char *body, size_t body_length, const char *mode, const char *credentials,
			 const char *redirect, const char **why)
{
	int req_mode = MODE_CORS, req_cred = CRED_SAME_ORIGIN, req_redirect = REDIRECT_FOLLOW;
	bool cross;

	struct jsfetch *j;
	nsurl *target = NULL;
	bool post;
	const char *s;

	*why = "NetworkError when attempting to fetch resource."; /* l10n-ignore: script-visible text, not interface */
	if (!owner || !document || !url || !method || strlen(url) > MAX_URL)
		return -1;
	post = !strcmp(method, "POST");
	if (!post && strcmp(method, "GET")) {
		*why = "Only the GET and POST methods are supported."; /* l10n-ignore: script-visible text, not interface */
		return -1;
	}
	if (post && body && body_length > MAX_REQUEST_BODY) {
		*why = "The request body is too large."; /* l10n-ignore: script-visible text, not interface */
		return -1;
	}
	if (count_owner(owner) >= CIUKI_JS_FETCH_PER_WINDOW) {
		*why = "Too many requests are pending."; /* l10n-ignore: script-visible text, not interface */
		return -1;
	}
	if (nsurl_join(document, url, &target) != NSERROR_OK || !is_web(target)) {
		if (target) nsurl_unref(target);
		*why = "Only http and https URLs can be fetched."; /* l10n-ignore: script-visible text, not interface */
		return -1;
	}
	if (mode && !strcmp(mode, "same-origin")) /* l10n-ignore: Fetch request mode */
		req_mode = MODE_SAME_ORIGIN;
	else if (mode && !strcmp(mode, "no-cors")) /* l10n-ignore: Fetch request mode */
		req_mode = MODE_NO_CORS;
	else if (mode && strcmp(mode, "cors")) { /* l10n-ignore: Fetch request mode */
		nsurl_unref(target);
		*why = "Unsupported request mode."; /* l10n-ignore: script-visible text, not interface */
		return -1;
	}
	if (credentials && !strcmp(credentials, "omit")) /* l10n-ignore: Fetch credentials mode */
		req_cred = CRED_OMIT;
	else if (credentials && !strcmp(credentials, "include")) /* l10n-ignore: Fetch credentials mode */
		req_cred = CRED_INCLUDE;
	else if (credentials && strcmp(credentials, "same-origin")) { /* l10n-ignore: Fetch credentials mode */
		nsurl_unref(target);
		*why = "Unsupported credentials mode."; /* l10n-ignore: script-visible text, not interface */
		return -1;
	}
	if (redirect && !strcmp(redirect, "error")) /* l10n-ignore: Fetch redirect mode */
		req_redirect = REDIRECT_ERROR;
	else if (redirect && !strcmp(redirect, "manual")) /* l10n-ignore: Fetch redirect mode */
		req_redirect = REDIRECT_MANUAL;
	else if (redirect && strcmp(redirect, "follow")) { /* l10n-ignore: Fetch redirect mode */
		nsurl_unref(target);
		*why = "Unsupported redirect mode."; /* l10n-ignore: script-visible text, not interface */
		return -1;
	}
	/* Fetch main fetch: a cross-origin request needs mode cors (or no-cors, which yields an opaque response);
	 * the document of an opaque origin (file:) is cross-origin to every http(s) URL. */
	cross = !same_origin(target, document);
	if (cross && req_mode == MODE_SAME_ORIGIN) {
		nsurl_unref(target);
		*why = "Cross-origin requests are blocked by the request mode (same-origin)."; /* l10n-ignore: script-visible text, not interface */
		return -1;
	}
	j = calloc(1, sizeof(*j));
	if (!j) {
		nsurl_unref(target);
		return -1;
	}
	j->owner = owner;
	j->ctx = ctx;
	j->id = id;
	j->url = target;
	j->document = nsurl_ref(document);
	j->mode = req_mode;
	j->cred = req_cred;
	j->redirect = req_redirect;
	j->taint = !cross ? TAINT_BASIC : req_mode == MODE_NO_CORS ? TAINT_OPAQUE : TAINT_CORS;
	serialize_origin(document, j->origin, sizeof(j->origin));
	j->hdr = calloc(MAX_HEADER_LINES + 1, sizeof(*j->hdr));
	if (!j->hdr)
		goto fail;
	if (post && body && body_length) {
		j->post = malloc(body_length + 1);
		if (!j->post) goto fail;
		memcpy(j->post, body, body_length);
		j->post[body_length] = 0;
		j->post_length = body_length;
	} else if (post) {
		j->post = strdup("");
	}
	for (s = headers ? headers : ""; *s; ) {
		const char *eol = strchr(s, '\n'), *colon;
		size_t n = eol ? (size_t) (eol - s) : strlen(s);
		if (n) {
			colon = memchr(s, ':', n);
			if (!colon || colon == s) { *why = "Invalid header."; goto fail; } /* l10n-ignore: script-visible text, not interface */
			for (const char *c = s; c < colon; c++)
				if (!token_char((unsigned char) *c)) { *why = "Invalid header name."; goto fail; } /* l10n-ignore: script-visible text, not interface */
			for (const char *c = colon; c < s + n; c++)
				if ((unsigned char) *c < 32 && *c != '\t') { *why = "Invalid header value."; goto fail; } /* l10n-ignore: script-visible text, not interface */
			if (!forbidden(s, (size_t) (colon - s)) && n < 4096) {
				if (j->nhdr == MAX_HEADER_LINES) { *why = "Too many headers."; goto fail; } /* l10n-ignore: script-visible text, not interface */
				j->hdr[j->nhdr] = malloc(n + 1);
				if (!j->hdr[j->nhdr]) goto fail;
				memcpy(j->hdr[j->nhdr], s, n);
				j->hdr[j->nhdr][n] = 0;
				j->nhdr++;
			}
		}
		s = eol ? eol + 1 : s + n;
	}
	classify_request(j);
	if (cross && req_mode == MODE_NO_CORS && j->unsafe) {
		*why = "A no-cors request cannot carry non-safelisted headers."; /* l10n-ignore: script-visible text, not interface */
		goto fail;
	}
	/* A cross-origin cors request with unsafe headers is preflighted first, unless the cache allows it. */
	j->stage = (cross && req_mode == MODE_CORS && j->need_preflight && !pf_permits(j)) ? STAGE_PREFLIGHT : STAGE_ACTUAL;
	if (cross && req_mode == MODE_CORS && j->need_preflight && j->stage == STAGE_ACTUAL)
		j->preflighted = true;
	j->next = requests;
	requests = j;
	j->in_start = true;
	if (start_fetch(j) != NSERROR_OK) {
		j->in_start = false;
		release(j);
		*why = "NetworkError when attempting to fetch resource."; /* l10n-ignore: script-visible text, not interface */
		return -1;
	}
	j->in_start = false;
	if (j->finished_in_start) {
		/* A synchronous failure still answers through the handler, never inside the caller's call. */
		j->scheduled = true;
		j->finished_in_start = false;
		guit->misc->schedule(0, restart, j);
	}
	return 0;
fail:
	nsurl_unref(j->url);
	nsurl_unref(j->document);
	for (unsigned i = 0; i < j->nhdr; i++) free(j->hdr[i]);
	free(j->hdr);
	free(j->post);
	free(j->unsafe);
	free(j);
	return -1;
}

void ciuki_js_fetch_abort(void *owner, int id)
{
	for (struct jsfetch *j = requests; j; j = j->next)
		if (j->owner == owner && j->id == id) {
			if (j->scheduled)
				guit->misc->schedule(-1, restart, j);
			if (j->fetch)
				fetch_abort(j->fetch);
			j->fetch = NULL;
			release(j);
			return;
		}
}

void ciuki_js_fetch_cancel(void *owner)
{
	struct jsfetch *j = requests;

	while (j) {
		struct jsfetch *next = j->next;
		if (j->owner == owner) {
			if (j->scheduled)
				guit->misc->schedule(-1, restart, j);
			if (j->fetch)
				fetch_abort(j->fetch);
			j->fetch = NULL;
			release(j);
		}
		j = next;
	}
}
