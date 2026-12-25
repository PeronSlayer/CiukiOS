/* SPDX-License-Identifier: MIT
 * fx-updatedist: the CiukiOS Update client core (ota.h; design
 * docs/design/ciukios-update.md 14.6). No platform calls: the I/O table
 * carries the network, the clock and call 99. HTTP/1.1 framing is the
 * browser's parser (sdk/netsurf/port/http.c); every body has a bound: the
 * feed 64 KB, its signature 80 bytes, a package its feed-declared size. */
/* The C library and the parser (zlib pulls unistd.h) come before ota.h:
 * ciuki/abi.h defines some POSIX names as macros of its own. */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "../../sdk/netsurf/port/http.h"
#include "ota.h"

#define RECV_BYTES CIUKI_HTTP_SLICE
#define BATCH_BYTES CIUKI_UPDATE_CACHE_DATA_MAX

const char *ota_status_word(enum ota_status s)
{
    static const char *const words[OTA_STATUS_COUNT] = {
        "ok", "up-to-date", "found", "other-version", "offline", "connection", "tls", "timeout", "http",
        "protocol", "bad-feed", "bad-signature", "old-feed", "expired", "interrupted", "damaged", "no-space",
        "busy", "denied", "cancelled", "system", "clock", "not-offered", "certificate", "record"
    };
    return (unsigned)s < OTA_STATUS_COUNT ? words[s] : "system";
}

/* ---- URLs ---- */
bool ota_url_text(const struct update_config *c, const char *relative, char *out, size_t cap)
{
    struct update_url base;
    size_t fn = strlen(c->feed), rn = strlen(relative);
    if (!update_url_parse(c->feed, fn, &base) || !update_feed_channel_ok(c->channel, strlen(c->channel)) ||
        !update_feed_relative_ok(relative, rn)) return false;
    while (fn && c->feed[fn - 1] == '/') fn--;
    int n = snprintf(out, cap, "%.*s/%s/%s", (int)fn, c->feed, c->channel, relative);
    return n > 0 && (size_t)n < cap;
}
bool ota_url(const struct update_config *c, const char *relative, struct update_url *out)
{
    char text[UPDATE_FEED_URL_MAX + 1];
    return ota_url_text(c, relative, text, sizeof(text)) && update_url_parse(text, strlen(text), out);
}
const char *ota_package_name(const struct update_feed_record *r)
{
    const char *slash = strrchr(r->url, '/');
    return slash ? slash + 1 : r->url;
}

/* ---- time ---- */
void ota_utc_text(int64_t seconds, char out[21])
{
    update_feed_utc_text(seconds, out);   /* round 3: the kernel's own formatter (ciuki/update_feed.h) */
}

/* ---- logging ---- */
static void say(const struct ota_io *io, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void say(const struct ota_io *io, const char *fmt, ...)
{
    if (!io->log) return;
    char line[200]; va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof(line), fmt, ap); va_end(ap);
    io->log(io->ctx, line);
}
static void reason_copy(char reason[96], const char *text)
{
    if (reason) snprintf(reason, 96, "%s", text ? text : "");
}

/* ---- one HTTP GET ---- */
struct get {
    const struct ota_io *io;
    uint64_t start;                       /* Range start, 0: none */
    size_t limit;                         /* body bound */
    bool (*head)(struct get *);           /* the status and headers are known; false stops */
    bool (*data)(struct get *, const uint8_t *, size_t);
    void *user;
    struct ciuki_http *http;              /* the parser (its status at HEAD) */
    unsigned status;
    bool content_range, multipart;
    uint64_t range_first, range_last, range_total;
    char location[UPDATE_FEED_URL_MAX + 1];
    bool location_ok;
    enum ota_status error;                /* the sink's reason to stop */
};
static bool header_is(const char *line, size_t n, const char *name, const char **value)
{
    size_t k = strlen(name);
    if (n <= k || strncasecmp(line, name, k) || line[k] != ':') return false;
    const char *v = line + k + 1; while (*v == ' ' || *v == '\t') v++;
    *value = v;
    return true;
}
static bool number(const char **s, uint64_t *out)
{
    const char *p = *s; uint64_t v = 0;
    if (*p < '0' || *p > '9') return false;
    while (*p >= '0' && *p <= '9') { if (v > (UINT64_MAX - 9) / 10) return false; v = v * 10 + (uint64_t)(*p++ - '0'); }
    *s = p; *out = v; return true;
}
static bool http_event(void *ctx, enum ciuki_http_event e, const void *data, size_t n)
{
    struct get *g = ctx;
    if (e == CIUKI_HTTP_HEADER) {
        char line[400]; if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, data, n); line[n] = 0;
        while (n && (line[n - 1] == '\r' || line[n - 1] == '\n' || line[n - 1] == ' ')) line[--n] = 0;
        const char *v;
        if (header_is(line, n, "Content-Range", &v)) {
            /* RFC 9110 14.4: "bytes first-last/complete" */
            uint64_t a, b, t;
            if (!strncasecmp(v, "bytes ", 6)) {
                v += 6;
                if (number(&v, &a) && *v++ == '-' && number(&v, &b) && *v++ == '/' && number(&v, &t) && !*v && a <= b && b < t) {
                    g->content_range = true; g->range_first = a; g->range_last = b; g->range_total = t;
                }
            }
        } else if (header_is(line, n, "Content-Type", &v)) {
            if (!strncasecmp(v, "multipart/", 10)) g->multipart = true;
        } else if (header_is(line, n, "Location", &v)) {
            /* RFC 9110 10.2.2: a URI reference, resolved against the request's
             * URI. Here an absolute http(s) URI or an absolute path ("/x/y",
             * not "//host"); anything else is not followed. */
            size_t vn = strlen(v); struct update_url u;
            g->location_ok = vn < sizeof(g->location) &&
                ((vn > 1 && v[0] == '/' && v[1] != '/') || (vn == 1 && v[0] == '/') || update_url_parse(v, vn, &u));
            if (g->location_ok) memcpy(g->location, v, vn + 1);
        }
        return true;
    }
    if (e == CIUKI_HTTP_HEAD) return g->head(g);
    return g->data(g, data, n);
}
static int send_all(const struct ota_io *io, const char *s, size_t n, uint64_t end)
{
    while (n) {
        long k = io->send(io->ctx, s, n, end);
        if (k < 0) return (int)k;
        if (!k || (size_t)k > n) return -OTA_CONNECTION;
        s += k; n -= (size_t)k;
    }
    return 0;
}
/* One request on a fresh connection. The connection is always closed. */
static enum ota_status get_once(struct get *g, const struct update_url *u, struct ciuki_http *http, uint8_t *buf)
{
    const struct ota_io *io = g->io;
    uint64_t end = io->now_ms(io->ctx) + OTA_TIMEOUT_MS;
    char request[512], range[48] = "", host[80];
    if (g->start) snprintf(range, sizeof(range), "Range: bytes=%llu-\r\n", (unsigned long long)g->start); /* l10n-ignore: HTTP request header */
    if (u->port != (u->https ? 443 : 80)) snprintf(host, sizeof(host), "%s:%u", u->host, (unsigned)u->port);
    else snprintf(host, sizeof(host), "%s", u->host);
    int rn = snprintf(request, sizeof(request),
                      "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: " OTA_USER_AGENT "\r\nAccept: */*\r\n" /* l10n-ignore: HTTP request */
                      "Accept-Encoding: identity\r\nCache-Control: no-cache\r\n%sConnection: close\r\n\r\n", /* l10n-ignore: HTTP request */
                      u->path[0] ? u->path : "/", host, range);
    if (rn <= 0 || (size_t)rn >= sizeof(request)) return OTA_SYSTEM;
    int e = io->open(io->ctx, u, end);
    if (e) return (enum ota_status)-e;
    e = send_all(io, request, (size_t)rn, end);
    ciuki_http_init(http, false, http_event, g);
    http->body_limit = g->limit;
    g->http = http;
    g->status = 0; g->content_range = g->multipart = g->location_ok = false; g->error = OTA_OK;
    while (!e && !http->done) {
        if (io->cancelled && io->cancelled(io->ctx)) { e = -OTA_CANCELLED; break; }
        if (ciuki_http_pending(http)) { if (!ciuki_http_drain(http)) e = g->error ? -(int)g->error : -OTA_PROTOCOL; continue; }
        long n = io->recv(io->ctx, buf, RECV_BYTES, end);
        if (n < 0) e = (int)n;
        else if ((size_t)n > RECV_BYTES) e = -OTA_PROTOCOL;
        else if (!n) { if (!ciuki_http_eof(http)) e = g->error ? -(int)g->error : g->status ? -OTA_INTERRUPTED : -OTA_CONNECTION; }
        else {
            end = io->now_ms(io->ctx) + OTA_TIMEOUT_MS;       /* idle timeout: bytes arrived */
            if (!ciuki_http_feed(http, buf, (size_t)n)) e = g->error ? -(int)g->error : -OTA_PROTOCOL;
        }
    }
    if (!e && g->error) e = -(int)g->error;
    ciuki_http_destroy(http);
    io->close(io->ctx);
    return (enum ota_status)-e;
}
/* The redirect target: an absolute URI, or an absolute path on the same
 * scheme, host and port as the request (RFC 3986 5.2.2). An https request is
 * never redirected to plain http. */
static bool redirect(const char *location, struct update_url *u)
{
    char text[UPDATE_FEED_URL_MAX + 1]; struct update_url next;
    if (location[0] == '/') {
        char port[8] = "";
        if (u->port != (u->https ? 443 : 80)) snprintf(port, sizeof(port), ":%u", (unsigned)u->port);
        int n = snprintf(text, sizeof(text), "%s://%s%s%s", u->https ? "https" : "http", u->host, port, location);
        if (n <= 0 || (size_t)n >= sizeof(text)) return false;
        location = text;
    }
    if (!update_url_parse(location, strlen(location), &next) || (u->https && !next.https)) return false;
    *u = next;
    return true;
}
/* GET with redirects (301/302/303/307/308, at most OTA_REDIRECTS). */
static enum ota_status get(struct get *g, struct update_url u)
{
    struct ciuki_http *http = calloc(1, sizeof(*http));
    uint8_t *buf = malloc(RECV_BYTES);
    enum ota_status s = OTA_SYSTEM;
    for (unsigned hop = 0; http && buf && hop <= OTA_REDIRECTS; hop++) {
        memset(http, 0, sizeof(*http));
        s = get_once(g, &u, http, buf);
        if (s != OTA_HTTP || !g->location_ok || (g->status != 301 && g->status != 302 && g->status != 303 &&
                                                g->status != 307 && g->status != 308)) break;
        if (!redirect(g->location, &u)) break;
    }
    free(http); free(buf);
    return s;
}

/* ---- small bodies (the feed and its signature) ---- */
struct memory { uint8_t *data; size_t used, cap; };
static bool memory_data(struct get *g, const uint8_t *d, size_t n)
{
    struct memory *m = g->user;
    if (n > m->cap - m->used) { g->error = OTA_BAD_FEED; return false; }
    memcpy(m->data + m->used, d, n); m->used += n;
    return true;
}
static bool fetch_head(struct get *g)
{
    g->status = g->http->status;
    if (g->status != 200) { g->error = OTA_HTTP; return false; }   /* a redirect is followed by get() */
    return true;
}
static enum ota_status fetch(const struct ota_io *io, const struct update_config *c, const char *leaf, struct memory *m, unsigned *http)
{
    struct update_url u;
    if (!ota_url(c, leaf, &u)) return OTA_SYSTEM;
    struct get g = { .io = io, .limit = m->cap, .head = fetch_head, .data = memory_data, .user = m };
    enum ota_status s = get(&g, u);
    *http = g.status;
    return s;
}

/* ---- matching (14.2) ---- */
static bool same(const char *a, const char *b) { return !strcmp(a, b); }
enum ota_status ota_match(const char *feed, size_t bytes, const struct ota_local *local, struct ota_check *out)
{
    const char *why = 0;
    if (!update_feed_parse(feed, bytes, &out->header, 0, 0, &why)) { reason_copy(out->reason, why); return out->status = OTA_BAD_FEED; }
    bool found = false, current = false;
    size_t needs = 0; out->needs[0] = 0; out->latest[0] = 0;
    for (uint32_t i = 1; i <= out->header.records; i++) {      /* records count from 1 (package=1) */
        struct update_feed_header h; struct update_feed_record r;
        if (!update_feed_parse(feed, bytes, &h, i, &r, &why)) { reason_copy(out->reason, why); return out->status = OTA_BAD_FEED; }
        if (!out->latest[0]) snprintf(out->latest, sizeof(out->latest), "%s", r.version);
        bool dos_ok = !r.has_dos || (local->dos_sha256[0] && same(r.dos_sha256, local->dos_sha256));
        if (!found && dos_ok && same(r.from_identity, local->identity)) { out->record = r; found = true; }
        if (same(r.to_identity, local->identity)) current = true;
        const char *label = r.from_version[0] ? r.from_version : 0;
        if (label && !strstr(out->needs, label) && needs + strlen(label) + 3 < sizeof(out->needs))
            needs += (size_t)snprintf(out->needs + needs, sizeof(out->needs) - needs, "%s%s", needs ? ", " : "", label);
    }
    if (found) return out->status = OTA_FOUND;
    if (current || !out->header.records) return out->status = OTA_UP_TO_DATE;
    return out->status = OTA_OTHER_VERSION;
}

static enum ota_status kernel_status(int e)
{
    switch (-e) {
    case EILSEQ: return OTA_BAD_SIGNATURE;
    case ESTALE: return OTA_OLD_FEED;
    case EINVAL: return OTA_BAD_FEED;
    case ENOSPC: return OTA_NO_SPACE;
    case EBUSY: return OTA_BUSY;
    case EPERM: case EACCES: return OTA_DENIED;
    default: return OTA_SYSTEM;
    }
}
/* FEED (round 3): EIO is the record of accepted feeds, damaged or unreadable.
 * Round 4 (fs/update_cache.c): only when the channel's last sequence cannot
 * be read from it (an administrator's ciuki-update repair gives it back) or
 * the disk failed; a damaged row whose sequence is readable keeps that floor:
 * an older feed is ESTALE (OTA_OLD_FEED), the same or a newer one restores
 * the record. */
static enum ota_status feed_status(int e)
{ return e == -EIO ? OTA_RECORD : kernel_status(e); }
/* BEGIN and STAGE: the kernel's admission of the package (round 2). */
static enum ota_status package_status(int e)
{
    switch (-e) {
    case ESTALE: return OTA_NOT_OFFERED;
    case ENOENT: return OTA_NOT_OFFERED;     /* BEGIN: no accepted feed for the channel */
    case EILSEQ: return OTA_DAMAGED;
    case EIO: return OTA_RECORD;             /* round 3: the record of accepted feeds; round 4: the channel's sequence unknown, or the disk */
    default: return kernel_status(e);
    }
}

enum ota_status ota_check(const struct ota_io *io, const struct update_config *c, const struct ota_local *local, struct ota_check *out)
{
    memset(out, 0, sizeof(*out));
    if (!io->online(io->ctx)) {
        say(io, "[update] check channel=%s result=offline", c->channel);
        return out->status = OTA_OFFLINE;
    }
    /* Round 2: the feed's expiry (TUF 5.4) needs the date. A clock that
     * cannot be read is reported, never a silent skip of the check; the TLS
     * layer refuses the same clocks (sdk/netsurf/port/tls.c ciuki_tls_clock). */
    int64_t now = io->utc ? io->utc(io->ctx) : -1;
    if (now < 0) {
        reason_copy(out->reason, "the date and time of this computer are not set"); /* l10n-ignore: reason= diagnostic of the key=value records and logs; the UI words each status */
        say(io, "[update] check channel=%s result=clock", c->channel);
        return out->status = OTA_CLOCK;
    }
    struct memory feed = { malloc(UPDATE_FEED_MAX), 0, UPDATE_FEED_MAX }, sig = { malloc(CIUKI_UPDATE_CACHE_SIGNATURE_MAX), 0, CIUKI_UPDATE_CACHE_SIGNATURE_MAX };
    enum ota_status s = feed.data && sig.data ? OTA_OK : OTA_SYSTEM;
    if (!s) s = fetch(io, c, "feed.txt", &feed, &out->http);
    if (!s) s = fetch(io, c, "feed.sig", &sig, &out->http);
    if (!s && (!feed.used || !sig.used)) s = OTA_BAD_FEED;
    /* The text is checked before the kernel records it: a malformed or
     * expired feed never moves the accepted sequence (TUF 5.4). */
    if (!s && ota_match((const char *)feed.data, feed.used, local, out) == OTA_BAD_FEED) s = OTA_BAD_FEED;
    if (!s && !update_feed_is(out->header.channel, strlen(out->header.channel), c->channel)) { s = OTA_BAD_FEED; reason_copy(out->reason, "the feed is for another channel"); } /* l10n-ignore: reason= diagnostic of the key=value records and logs; the UI words each status */
    if (!s) {
        char text[21];
        ota_utc_text(now, text);
        if (update_feed_time_cmp(text, out->header.expires) >= 0) { s = OTA_EXPIRED; reason_copy(out->reason, "the feed has expired"); } /* l10n-ignore: reason= diagnostic of the key=value records and logs; the UI words each status */
    }
    if (!s) {
        struct ciuki_update_cache job; memset(&job, 0, sizeof(job));
        job.action = CIUKI_UPDATE_CACHE_FEED; job.length = (uint32_t)feed.used;
        job.signature_bytes = (uint32_t)sig.used; memcpy(job.signature, sig.data, sig.used);
        snprintf(job.channel, sizeof(job.channel), "%s", c->channel);
        int e = io->cache(io->ctx, &job, feed.data);
        if (e) { s = feed_status(e); reason_copy(out->reason, job.reason); }
    }
    enum ota_status verdict = s ? s : out->status;
    if (s) out->status = s;
    say(io, "[update] check channel=%s sequence=%u http=%u result=%s%s%s", c->channel, out->header.sequence, out->http,
        ota_status_word(verdict), verdict == OTA_FOUND ? " version=" : "", verdict == OTA_FOUND ? out->record.version : "");
    free(feed.data); free(sig.data);
    return out->status;
}

/* ---- the package download ---- */
struct download {
    const struct ota_io *io;
    const struct update_feed_record *r;
    struct ciuki_update_cache *state;
    uint64_t skip;                 /* a 200 reply to a Range request: the held prefix to drop */
    uint32_t held;
    uint8_t *batch; size_t batched;
    bool restart;                  /* 416: the cached prefix is not this file; start over */
    int kernel;                    /* the last refusal from the cache */
};
static bool flush_batch(struct get *g)
{
    struct download *d = g->user;
    if (!d->batched) return true;
    struct ciuki_update_cache *job = d->state;
    memset(job, 0, sizeof(*job));
    job->action = CIUKI_UPDATE_CACHE_WRITE; job->offset = d->held;
    job->length = (uint32_t)d->batched;
    int e = d->io->cache(d->io->ctx, job, d->batch);
    if (e) { d->kernel = e; g->error = e == -EILSEQ ? OTA_DAMAGED : kernel_status(e); return false; }
    d->held = job->held; d->batched = 0;
    if (d->io->progress) d->io->progress(d->io->ctx, d->held, d->r->size);
    return true;
}
static bool download_head(struct get *g)
{
    struct download *d = g->user;
    unsigned status = g->status = g->http->status;
    if (status == 206) {
        /* RFC 9110 14.4/15.3.7: one range, starting where the cache ends. */
        if (g->multipart || !g->content_range || g->range_first != d->held || g->range_total != d->r->size ||
            g->range_last != (uint64_t)d->r->size - 1) { g->error = OTA_PROTOCOL; return false; }
        d->skip = 0; return true;
    }
    if (status == 200) { d->skip = d->held; return true; }          /* the server ignored Range (RFC 9110 14.2) */
    if (status == 416 && d->held) { d->restart = true; g->error = OTA_INTERRUPTED; return false; }
    g->error = OTA_HTTP;
    return false;
}
static bool download_data(struct get *g, const uint8_t *p, size_t n)
{
    struct download *d = g->user;
    if (d->skip) { size_t k = n < d->skip ? n : (size_t)d->skip; d->skip -= k; p += k; n -= k; }
    while (n) {
        if ((uint64_t)d->held + d->batched + n > d->r->size) { g->error = OTA_PROTOCOL; return false; }
        size_t room = BATCH_BYTES - d->batched, k = n < room ? n : room;
        memcpy(d->batch + d->batched, p, k); d->batched += k; p += k; n -= k;
        if (d->batched == BATCH_BYTES && !flush_batch(g)) return false;
    }
    if (d->io->cancelled && d->io->cancelled(d->io->ctx)) { g->error = OTA_CANCELLED; return false; }
    return true;
}
static int cache_call(const struct ota_io *io, struct ciuki_update_cache *job, unsigned action, const char *channel)
{
    memset(job, 0, sizeof(*job));
    job->action = action;
    if (channel) snprintf(job->channel, sizeof(job->channel), "%s", channel);
    return io->cache(io->ctx, job, 0);
}
static int begin(const struct ota_io *io, const struct update_config *c, const struct update_feed_record *r, struct ciuki_update_cache *job)
{
    memset(job, 0, sizeof(*job));
    job->action = CIUKI_UPDATE_CACHE_BEGIN; job->total = r->size;
    snprintf(job->channel, sizeof(job->channel), "%s", c->channel);
    snprintf(job->sha256, sizeof(job->sha256), "%s", r->sha256);
    snprintf(job->name, sizeof(job->name), "%s", ota_package_name(r));
    return io->cache(io->ctx, job, 0);
}
static bool holds(const struct ciuki_update_cache *job, const struct update_feed_record *r)
{
    return (job->flags & CIUKI_UPDATE_CACHE_SELECTED) && job->total == r->size && same(job->sha256, r->sha256) &&
           same(job->name, ota_package_name(r));
}
int ota_floor(const struct ota_io *io, const char *channel, struct ota_floor_info *out)
{
    struct ciuki_update_cache job;
    memset(out, 0, sizeof(*out));
    int e = cache_call(io, &job, CIUKI_UPDATE_CACHE_INFO, channel);
    reason_copy(out->reason, job.reason);
    if (e) return e;
    out->unknown = (job.flags & CIUKI_UPDATE_CACHE_FLOOR_UNKNOWN) != 0;
    out->damaged = (job.flags & CIUKI_UPDATE_CACHE_DAMAGED) != 0;
    out->floor = out->unknown ? 0 : job.sequence;
    return 0;
}
bool ota_repair_confirm_needed(const struct ota_io *io, const char *channel, uint32_t given)
{
    if (!given) return false;
    struct ota_floor_info f;
    return ota_floor(io, channel, &f) || f.unknown;
}
static int floor_lines(const struct ota_floor_info *f, char *out, size_t cap)
{
    char floor[16];
    if (f->unknown) snprintf(floor, sizeof(floor), "unknown"); else snprintf(floor, sizeof(floor), "%u", (unsigned)f->floor);
    return snprintf(out, cap, "floor=%s\nrecord=%s\n", floor, f->damaged ? "damaged" : "sound");
}
bool ota_repair_preview(const struct ota_io *io, const char *channel, uint32_t given, char *out, size_t cap)
{
    struct ota_floor_info f;
    if (!out || !cap || ota_floor(io, channel, &f)) return false;
    int n = floor_lines(&f, out, cap);
    if (n > 0 && (size_t)n < cap && given && f.damaged && !f.unknown) n += snprintf(out + n, cap - (size_t)n, "given=%u used=no\n", (unsigned)given);
    if (n < 0 || (size_t)n >= cap) { out[0] = 0; return false; }
    return true;
}
bool ota_reset_preview(const struct ota_io *io, const char *channel, uint32_t to, char *out, size_t cap)
{
    struct ota_floor_info f;
    if (!out || !cap || !to || ota_floor(io, channel, &f)) return false;
    int n = floor_lines(&f, out, cap);
    if (n > 0 && (size_t)n < cap)
        n += snprintf(out + n, cap - (size_t)n, "reset=%u\nchange=%s\n", (unsigned)to,
                      f.unknown ? "unknown" : to < f.floor ? "lower" : to > f.floor ? "higher" : "same");
    if (n < 0 || (size_t)n >= cap) { out[0] = 0; return false; }
    return true;
}
bool ota_sequence_text(const char *s, size_t n, uint32_t *out)
{
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ')) n--;
    if (!n || n > 10 || (s[0] == '0' && n > 1)) return false;
    uint64_t v = 0;
    for (size_t i = 0; i < n; i++) { if (s[i] < '0' || s[i] > '9') return false; v = v * 10u + (unsigned)(s[i] - '0'); }
    if (!v || v > UINT32_MAX) return false;
    if (out) *out = (uint32_t)v;
    return true;
}
bool ota_confirm_number(const char *typed, uint32_t n)
{
    uint32_t again = 0;
    return typed && n && ota_sequence_text(typed, strlen(typed), &again) && again == n;
}
/* Round 6 (finding 4): INFO's -errno; EBUSY while an update operation runs. */
static int cached_info(const struct ota_io *io, const struct update_config *c, const struct update_feed_record *r,
                       struct ciuki_update_cache *job, bool *complete)
{
    int e = cache_call(io, job, CIUKI_UPDATE_CACHE_INFO, c->channel);
    *complete = !e && (job->flags & CIUKI_UPDATE_CACHE_COMPLETE) && holds(job, r);
    return e;
}
bool ota_cached(const struct ota_io *io, const struct update_config *c, const struct update_feed_record *r, struct ciuki_update_cache *job)
{
    bool complete;
    (void)cached_info(io, c, r, job, &complete);
    return complete;
}
enum ota_status ota_space(const struct ota_io *io, const struct update_feed_record *r, uint32_t held, uint64_t *needed)
{
    uint64_t need = ota_space_needed(r, held), free_bytes = 0;
    if (needed) *needed = need;
    if (!io->disk_free || io->disk_free(io->ctx, &free_bytes)) return OTA_OK;   /* unknown: the kernel's ENOSPC decides */
    return free_bytes < need ? OTA_NO_SPACE : OTA_OK;
}
enum ota_status ota_install(const struct ota_io *io, const struct update_config *c, const struct update_feed_record *r,
                            struct ciuki_update_cache *state, uint64_t *needed)
{
    const char *name = ota_package_name(r);
    if (needed) *needed = 0;
    enum ota_status s = OTA_OK;
    /* The download must be complete before the space check means anything:
     * the bytes of the package are already on drive C:. */
    bool complete;
    int info = cached_info(io, c, r, state, &complete);
    if (info) {                                       /* round 6: EBUSY is OTA_BUSY, not a missing download */
        s = info == -EIO ? OTA_SYSTEM : kernel_status(info);
        state->error = info;
    } else if (!complete) {
        s = (state->flags & CIUKI_UPDATE_CACHE_COMPLETE) ? OTA_NOT_OFFERED : OTA_INTERRUPTED;
        state->error = s == OTA_NOT_OFFERED ? -ESTALE : -ENOENT;
    } else if ((s = ota_space(io, r, r->size, needed)) != OTA_OK) {
        state->error = -ENOSPC;
        reason_copy(state->reason, "not enough free space on drive C: to install the update"); /* l10n-ignore: reason= diagnostic of the key=value records and logs; the UI words each status */
    } else {
        memset(state, 0, sizeof(*state));
        state->action = CIUKI_UPDATE_CACHE_STAGE;
        snprintf(state->channel, sizeof(state->channel), "%s", c->channel);
        snprintf(state->sha256, sizeof(state->sha256), "%s", r->sha256);
        int e = io->cache(io->ctx, state, 0);
        state->error = e;
        s = e ? package_status(e) : OTA_OK;
        if (e == -ENOENT) s = OTA_INTERRUPTED;               /* STAGE: no complete download */
    }
    say(io, "[update] install package=%s result=%s", name, ota_status_word(s));
    return s;
}
enum ota_status ota_download(const struct ota_io *io, const struct update_config *c, const struct update_feed_record *r,
                             struct ciuki_update_cache *state, char reason[96])
{
    reason_copy(reason, "");
    const char *name = ota_package_name(r);
    struct update_url u;
    if (!ota_url(c, r->url, &u)) { reason_copy(reason, "the package address is not valid"); return OTA_SYSTEM; } /* l10n-ignore: reason= diagnostic of the key=value records and logs; the UI words each status */
    /* A complete download is OTA_OK without the network; otherwise the free
     * space it still needs is checked before any byte is fetched. */
    bool complete;
    int info = cached_info(io, c, r, state, &complete);
    if (info == -EBUSY) {                             /* round 6: an update operation or another program holds the files */
        reason_copy(reason, state->reason);
        say(io, "[update] download package=%s result=busy", name);
        return OTA_BUSY;
    }
    if (complete) { say(io, "[update] download package=%s held=%u size=%u result=ok", name, state->held, r->size); return OTA_OK; }
    uint32_t held = holds(state, r) ? state->held : 0;
    if (ota_space(io, r, held, 0) != OTA_OK) {
        reason_copy(reason, "not enough free space on drive C: for the update"); /* l10n-ignore: reason= diagnostic of the key=value records and logs; the UI words each status */
        state->held = held;
        say(io, "[update] download package=%s held=%u size=%u result=no-space", name, held, r->size);
        return OTA_NO_SPACE;
    }
    if (!io->online(io->ctx)) { say(io, "[update] download package=%s result=offline", name); return OTA_OFFLINE; }
    struct download d = { .io = io, .r = r, .state = state, .batch = malloc(BATCH_BYTES) };
    if (!d.batch) return OTA_SYSTEM;
    enum ota_status s = OTA_OK;
    bool restarted = false;
    unsigned attempts = 0;
    for (;;) {
        int e = begin(io, c, r, state);
        if (e) { s = package_status(e); reason_copy(reason, state->reason); break; }
        if (state->flags & CIUKI_UPDATE_CACHE_COMPLETE) { s = OTA_OK; break; }
        d.held = state->held; d.batched = 0; d.restart = false; d.kernel = 0;
        if (d.held == r->size) {                     /* whole but unchecked (a cut during the check) */
            memset(state, 0, sizeof(*state)); state->action = CIUKI_UPDATE_CACHE_WRITE; state->offset = d.held;
            e = io->cache(io->ctx, state, 0);
            s = e ? (e == -EILSEQ ? OTA_DAMAGED : kernel_status(e)) : OTA_OK;
            reason_copy(reason, state->reason);
            break;
        }
        uint32_t before = d.held;
        struct get g = { .io = io, .start = d.held, .limit = r->size, .head = download_head, .data = download_data, .user = &d };
        s = get(&g, u);
        if ((s == OTA_OK || s == OTA_INTERRUPTED || s == OTA_CONNECTION || s == OTA_TIMEOUT) && !d.kernel) {
            struct get flush = g; flush.error = OTA_OK;
            if (!flush_batch(&flush)) s = flush.error;
        }
        if (d.kernel) { reason_copy(reason, state->reason); if (s == OTA_OK) s = d.kernel == -EILSEQ ? OTA_DAMAGED : kernel_status(d.kernel); }
        if (s == OTA_OK && d.held == r->size) {
            s = (state->flags & CIUKI_UPDATE_CACHE_COMPLETE) ? OTA_OK : OTA_DAMAGED;
            reason_copy(reason, state->reason);
            break;
        }
        if (s == OTA_OK) {                           /* a complete reply shorter than the feed says */
            s = OTA_PROTOCOL; reason_copy(reason, "the server's file is not the size the feed gives"); /* l10n-ignore: reason= diagnostic of the key=value records and logs; the UI words each status */
            break;
        }
        if (d.restart && !restarted) {               /* 416: the server's file is not the one cached */
            restarted = true;
            (void)cache_call(io, state, CIUKI_UPDATE_CACHE_CLEAR, 0);
            continue;
        }
        if (s != OTA_INTERRUPTED && s != OTA_CONNECTION && s != OTA_TIMEOUT) break;
        if (d.held == before || ++attempts >= OTA_ATTEMPTS) break;   /* no progress: try at the next check */
    }
    if (s == OTA_DAMAGED && !reason[0]) reason_copy(reason, "the downloaded package was damaged and was removed"); /* l10n-ignore: reason= diagnostic of the key=value records and logs; the UI words each status */
    say(io, "[update] download package=%s held=%u size=%u result=%s", name, d.held, r->size, ota_status_word(s));
    free(d.batch);
    return s;
}

/* ---- the agent's schedule ---- */
bool ota_due(const struct ota_schedule *s, unsigned automatic, bool online, uint64_t now_ms, int64_t now_utc)
{
    if (automatic == UPDATE_AUTO_OFF || !online) return false;
    if (now_ms - s->logon_ms < OTA_FIRST_CHECK_MS) return false;
    if (s->failed_ms && now_ms - s->failed_ms < (s->retry_ms ? s->retry_ms : OTA_RETRY_MS)) return false;
    if (s->last_check_utc < 0 || now_utc < 0) return true;
    /* A clock set back by more than a day counts as due (CUN keeps a time
     * record and checks again once 24 hours have passed). */
    return now_utc - s->last_check_utc >= (int64_t)OTA_INTERVAL_S || now_utc + (int64_t)OTA_INTERVAL_S < s->last_check_utc;
}
/* ---- the stored feed (round 3) ---- */
int64_t ota_feed_issued(const char *text, size_t bytes)
{
    struct update_feed_header h;
    if (!text || !update_feed_parse(text, bytes, &h, 0, NULL, NULL)) return -1;
    return update_feed_time_seconds(h.issued);
}
enum ota_status ota_stored_feed(const char *text, size_t bytes, const char *channel, int64_t now_utc,
                                struct update_feed_header *header, char reason[96])
{
    struct update_feed_header scratch, *h = header ? header : &scratch;
    const char *why = NULL; char unused[96], *r = reason ? reason : unused, when[21];
    r[0] = 0;
    if (!text || !update_feed_parse(text, bytes, h, 0, NULL, &why)) { reason_copy(r, why ? why : "malformed feed"); return OTA_BAD_FEED; } /* l10n-ignore: reason= diagnostic of the key=value records and logs; the UI words each status */
    if (!channel || !update_feed_is(h->channel, strlen(h->channel), channel)) { reason_copy(r, "the feed is for another channel"); return OTA_BAD_FEED; } /* l10n-ignore: reason= diagnostic of the key=value records and logs; the UI words each status */
    if (now_utc < 0) { reason_copy(r, "the date and time of this computer are not set"); return OTA_CLOCK; } /* l10n-ignore: reason= diagnostic of the key=value records and logs; the UI words each status */
    ota_utc_text(now_utc, when);
    if (update_feed_time_cmp(when, h->expires) >= 0) { reason_copy(r, "the feed has expired"); return OTA_EXPIRED; } /* l10n-ignore: reason= diagnostic of the key=value records and logs; the UI words each status */
    return OTA_OK;
}

void ota_schedule_failed(struct ota_schedule *s, enum ota_status status, uint64_t now_ms)
{
    s->failed_ms = now_ms ? now_ms : 1;
    s->retry_ms = status == OTA_CLOCK ? (uint64_t)OTA_INTERVAL_S * 1000u : OTA_RETRY_MS;
}
enum ota_agent_step ota_agent_step(unsigned automatic, enum ota_status checked, bool cached_complete, bool pending)
{
    if (checked != OTA_FOUND || pending || automatic == UPDATE_AUTO_OFF) return OTA_STEP_NOTHING;
    if (cached_complete) return OTA_STEP_NOTIFY_READY;
    return automatic == UPDATE_AUTO_DOWNLOAD ? OTA_STEP_DOWNLOAD : OTA_STEP_NOTIFY_AVAILABLE;
}
