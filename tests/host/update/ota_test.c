/* fx-updatedist: the CiukiOS Update client (apps/update/ota.c) and its
 * background agent (apps/update/agent.c, included here) against an
 * in-process HTTP double and a model of the kernel's download cache (the
 * kernel's own code is tests/host/fs/test_update_cache.c). Synthetic mode
 * (no arguments): up to date; update found and downloaded; an interrupted
 * download resumed with Range (206), from a server that ignores Range (200)
 * and after a 416; a hash mismatch (the download is removed); a version or
 * edition the feed does not serve (the wrong-version message); no network;
 * an expired, malformed, other-channel, replayed (older sequence) or
 * badly signed feed; a redirect; a Guest refused; the agent's schedule and
 * the three Automatic Updates settings with an administrator and a standard
 * user. The feed signature here is a stub (the first four bytes of the
 * message's SHA-256).
 * Round 2: the model admits, as the kernel does, only the configured channel,
 * at BEGIN only the package the accepted feed offers to this computer, and
 * stages (STAGE, administrators) only the expected complete download the
 * feed still offers; the client's clock refusal (OTA_CLOCK, the agent's
 * 24-hour retry), the free-space checks before a download and before an
 * installation, installation by the record shown, and redirects to an
 * absolute path (never https to http).
 * Release mode (`ota_test --release <site> <public point hex>`, driven by
 * tests/host/test_update_release.py): the real output of make_update.py
 * release (or feed-init: a header-only feed reads "up to date")
 * with a real ECDSA P-256 key, checked with BearSSL (fs/update_sign.c)
 * over the domain prefix: every record's computer finds its package,
 * downloads it and the package signature verifies; a computer at a target
 * identity is up to date; another one gets the wrong-version answer; the
 * package signature does not pass as the feed signature.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
/* The C library first: ciuki/abi.h (through ota.h) defines some of its names as macros. */
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "../../../apps/update/agent.c"
#include "../../../apps/update/ota_tls.h"
#include <ciuki/update.h>
#include <ciuki/sha256.h>
#include <assert.h>
#include <stdarg.h>

static unsigned failures, checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

static void hexof(const void *d, size_t n, char out[65]) { uint8_t h[32]; sha256(d, n, h); update_hex(h, 32, out, 65); }

/* ---- the kernel cache model (call 99 UPDATE_CACHE) ---- */
static struct {
    bool release; uint8_t point[65];
    bool guest, busy, standard;          /* standard: not an administrator (STAGE refused) */
    uint64_t free_bytes;
    uint32_t sequence; char feed_sha[65];
    bool selected, complete; char sha[65], name[64]; uint32_t total, held; uint8_t *data;
    unsigned feeds, writes, clears, stages;
    char channel[32];                    /* update.cfg's channel */
    char feed[8192]; size_t feed_n;      /* the accepted feed */
    char staged_sha[65];
    bool damaged;                        /* round 3: FEEDSEQ.TXT damaged: FEED, BEGIN and STAGE answer EIO */
    const char *stage_stale;             /* round 4: STAGE's admission answers ESTALE with these words */
    bool record_damaged, floor_unknown;  /* round 5: INFO's DAMAGED and FLOOR_UNKNOWN flags */
    bool info_busy;                      /* round 6: INFO waited for the update flag and answers EBUSY */
    bool share_busy;                     /* round 6: another program holds an update file: every action EBUSY */
    unsigned resets, begins;             /* round 6: RESET and BEGIN calls */
} K;
/* This computer as the kernel reads it (SFC.LST identity, UNIFIED.SHA): the last computer() made. */
static char M_identity[65], M_dos[65];
static int offered(const char *sha, uint32_t size, const char *name)
{
    struct update_feed_header h; struct update_feed_record r;
    if (!K.feed_n) return -ENOENT;
    return update_feed_offer(K.feed, K.feed_n, M_identity, M_dos, sha, size, name, &h, &r) ? 0 : -ESTALE;
}
static int verify(const uint8_t *m, size_t n, const uint8_t *sig, size_t sl)
{
    if (K.release) return update_verify_signature_key(m, n, sig, sl, K.point, 65);
    uint8_t h[32]; sha256(m, n, h);
    return sl == 4 && !memcmp(sig, h, 4) ? 0 : -EILSEQ;
}
static int package_check(void)
{
    char hex[65]; hexof(K.data, K.total, hex);
    if (strcmp(hex, K.sha)) return -EILSEQ;
    if (!K.release) return 0;
    if (K.total < 16 || memcmp(K.data, "CUP1", 4)) return -EILSEQ;
    uint32_t m = (uint32_t)K.data[4] | (uint32_t)K.data[5] << 8 | (uint32_t)K.data[6] << 16 | (uint32_t)K.data[7] << 24;
    uint32_t s = (uint32_t)K.data[8] | (uint32_t)K.data[9] << 8 | (uint32_t)K.data[10] << 16 | (uint32_t)K.data[11] << 24;
    if ((uint64_t)16 + m + s > K.total) return -EILSEQ;
    return update_verify_signature_key(K.data + 16, m, K.data + 16 + m, s, K.point, 65) ? -EILSEQ : 0;
}
static void fill(struct ciuki_update_cache *j)
{
    j->flags = (K.selected ? CIUKI_UPDATE_CACHE_SELECTED : 0u) | (K.complete ? CIUKI_UPDATE_CACHE_COMPLETE : 0u) |
               (K.record_damaged ? CIUKI_UPDATE_CACHE_DAMAGED : 0u) | (K.floor_unknown ? CIUKI_UPDATE_CACHE_FLOOR_UNKNOWN : 0u);
    j->total = K.total; j->held = K.held; j->sequence = K.sequence;
    snprintf(j->sha256, sizeof(j->sha256), "%s", K.sha); snprintf(j->name, sizeof(j->name), "%s", K.name);
}
static void clear(void) { K.selected = K.complete = false; K.total = K.held = 0; K.sha[0] = K.name[0] = 0; free(K.data); K.data = 0; }
static int kernel(void *ctx, struct ciuki_update_cache *j, const void *data)
{
    (void)ctx;
    if (j->action != CIUKI_UPDATE_CACHE_INFO && K.guest) { snprintf(j->reason, 96, "Guest"); return -EPERM; }
    if (j->action != CIUKI_UPDATE_CACHE_INFO && K.busy) return -EBUSY;
    if ((j->action == CIUKI_UPDATE_CACHE_INFO && K.info_busy) || K.share_busy) {
        snprintf(j->reason, 96, "%s", K.share_busy ? "another program is using the update files; try again later"
                                                   : "an update operation is in progress; try again later");
        return -EBUSY;
    }
    if (K.damaged && (j->action == CIUKI_UPDATE_CACHE_FEED || j->action == CIUKI_UPDATE_CACHE_BEGIN || j->action == CIUKI_UPDATE_CACHE_STAGE)) {
        if (j->action == CIUKI_UPDATE_CACHE_FEED) K.feeds++;
        fill(j); snprintf(j->reason, 96, "the record of accepted feeds is damaged"); return -EIO;
    }
    switch (j->action) {
    case CIUKI_UPDATE_CACHE_INFO: fill(j); return 0;
    case CIUKI_UPDATE_CACHE_FEED: {
        K.feeds++;
        if (strcmp(j->channel, K.channel)) { snprintf(j->reason, 96, "this computer is not set to receive updates from that channel"); return -EINVAL; }
        size_t n = UPDATE_FEED_DOMAIN_BYTES + j->length;
        uint8_t *m = malloc(n); assert(m);
        memcpy(m, UPDATE_FEED_DOMAIN, UPDATE_FEED_DOMAIN_BYTES); memcpy(m + UPDATE_FEED_DOMAIN_BYTES, data, j->length);
        struct update_feed_header h; int e = 0; char hex[65];
        if (!update_feed_parse((const char *)m + UPDATE_FEED_DOMAIN_BYTES, j->length, &h, 0, 0, 0) || strcmp(h.channel, j->channel)) e = -EINVAL;
        else if (verify(m, n, j->signature, j->signature_bytes)) e = -EILSEQ;
        else {
            hexof(m + UPDATE_FEED_DOMAIN_BYTES, j->length, hex);
            if (h.sequence < K.sequence || (h.sequence == K.sequence && strcmp(hex, K.feed_sha))) e = -ESTALE;
            else { K.sequence = h.sequence; memcpy(K.feed_sha, hex, 65); memcpy(K.feed, data, j->length); K.feed_n = j->length; }
        }
        free(m); fill(j);
        snprintf(j->reason, 96, "%s", e == -EILSEQ ? "the feed signature is not valid" : e == -ESTALE ? "the feed is older than one already accepted" : e ? "bad feed" : "feed accepted");
        return e;
    }
    case CIUKI_UPDATE_CACHE_RESET:                       /* round 6: the exact floor, administrators */
        if (K.standard || K.guest) { snprintf(j->reason, 96, "administrator authority required"); return -EPERM; }
        if (!j->sequence) { snprintf(j->reason, 96, "the sequence to set must be given"); return -EINVAL; }
        K.resets++; K.sequence = j->sequence; K.floor_unknown = K.record_damaged = false; fill(j);
        snprintf(j->reason, 96, "the floor of the update channel was set"); return 0;
    case CIUKI_UPDATE_CACHE_BEGIN: {
        K.begins++;
        if (strcmp(j->channel, K.channel)) { fill(j); return -EINVAL; }
        int e = offered(j->sha256, j->total, j->name);
        if (e) { fill(j); snprintf(j->reason, 96, "the update feed does not offer this package to this computer"); return e; }
        if (K.selected && !strcmp(K.sha, j->sha256) && K.total == j->total && !strcmp(K.name, j->name)) { fill(j); return 0; }
        clear();
        if ((uint64_t)j->total + (16u << 20) > K.free_bytes) { snprintf(j->reason, 96, "not enough free space"); return -ENOSPC; }
        K.selected = true; K.total = j->total; snprintf(K.sha, 65, "%s", j->sha256); snprintf(K.name, 64, "%s", j->name);
        K.data = malloc(K.total ? K.total : 1); assert(K.data);
        fill(j); return 0;
    }
    case CIUKI_UPDATE_CACHE_WRITE: {
        K.writes++;
        if (!K.selected) return -ENOENT;
        if (K.complete) { fill(j); return 0; }
        if (j->offset != K.held) return -ERANGE;
        if (j->length > CIUKI_UPDATE_CACHE_DATA_MAX || j->length > K.total - K.held) return -EINVAL;
        if (j->length) memcpy(K.data + K.held, data, j->length);
        K.held += j->length;
        if (K.held == K.total) {
            int e = package_check();
            if (e) { clear(); fill(j); snprintf(j->reason, 96, "the downloaded package is damaged; it was removed"); return e; }
            K.complete = true;
        }
        fill(j); return 0;
    }
    case CIUKI_UPDATE_CACHE_CLEAR:
        if (K.standard && K.complete && !offered(K.sha, K.total, K.name)) { fill(j); return -EACCES; }
        K.clears++; clear(); fill(j); return 0;
    case CIUKI_UPDATE_CACHE_STAGE: {
        if (K.standard || K.guest) { snprintf(j->reason, 96, "administrator authority required"); return -EPERM; }
        if (strcmp(j->channel, K.channel)) return -EINVAL;
        if (!K.selected || !K.complete) { snprintf(j->reason, 96, "the update has not been downloaded completely"); return -ENOENT; }
        if (strcmp(K.sha, j->sha256)) { snprintf(j->reason, 96, "the downloaded package is not the update shown"); return -ESTALE; }
        if (offered(K.sha, K.total, K.name)) { snprintf(j->reason, 96, "the update feed no longer offers the downloaded package to this computer"); return -ESTALE; }
        if (K.stage_stale) { snprintf(j->reason, 96, "%s", K.stage_stale); return -ESTALE; }
        K.stages++; snprintf(K.staged_sha, 65, "%s", K.sha); snprintf(j->reason, 96, "installed");
        return 0;
    }
    default: return -EINVAL;
    }
}

/* ---- the HTTP double ---- */
enum range_mode { RANGE_HONOR, RANGE_IGNORE, RANGE_WRONG, RANGE_CUSTOM };
struct route { char path[200]; const uint8_t *data; size_t size; unsigned status; char location[160]; };
static struct {
    struct route routes[160]; unsigned nroutes;
    bool online; enum range_mode range; bool chunked;
    size_t cut_after; unsigned cuts_left;       /* package bodies cut after this many bytes */
    unsigned requests, open_budget;              /* open_budget: connections after this count fail */
    int open_status;                             /* round 3: a transport failure (-OTA_*) for every connection */
    long range_from; char host[80]; char path[200];
    bool open; char req[4096]; size_t req_len; uint8_t *resp; size_t resp_len, resp_at;
    uint64_t now; int64_t utc;
    bool disk_known; uint64_t disk_free;     /* drive C:'s free space as the client reads it */
    char range_head[200];                    /* RANGE_CUSTOM: the 206 reply's header lines after the status line */
} S;
static struct route *route(const char *path)
{
    for (unsigned i = 0; i < S.nroutes; i++) if (!strcmp(S.routes[i].path, path)) return &S.routes[i];
    return 0;
}
static void serve(const char *path, const void *data, size_t size)
{
    struct route *r = route(path);
    if (!r) { assert(S.nroutes < 160); r = &S.routes[S.nroutes++]; }
    memset(r, 0, sizeof(*r)); snprintf(r->path, sizeof(r->path), "%s", path); r->data = data; r->size = size; r->status = 200;
}
static void respond(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    char head[600]; int n = vsnprintf(head, sizeof(head), fmt, ap); va_end(ap);
    S.resp = realloc(S.resp, S.resp_len + (size_t)n); memcpy(S.resp + S.resp_len, head, (size_t)n); S.resp_len += (size_t)n;
}
static void body(const uint8_t *d, size_t n)
{
    S.resp = realloc(S.resp, S.resp_len + n + 1); memcpy(S.resp + S.resp_len, d, n); S.resp_len += n;
}
static void build_response(void)
{
    char method[8], path[200]; S.req[S.req_len] = 0;
    CHECK(sscanf(S.req, "%7s %199s HTTP/1.1", method, path) == 2 && !strcmp(method, "GET"));
    snprintf(S.path, sizeof(S.path), "%s", path);
    const char *host = strstr(S.req, "\r\nHost: ");
    CHECK(host != NULL);
    if (host) { host += 8; size_t k = strcspn(host, "\r"); snprintf(S.host, sizeof(S.host), "%.*s", (int)k, host); }
    const char *range = strstr(S.req, "\r\nRange: bytes=");
    S.range_from = range ? strtol(range + 15, NULL, 10) : -1;
    S.resp_len = S.resp_at = 0; free(S.resp); S.resp = 0;
    struct route *r = route(path);
    if (!r) { respond("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n"); return; }
    if (r->status == 301) { respond("HTTP/1.1 301 Moved Permanently\r\nLocation: %s\r\nContent-Length: 0\r\n\r\n", r->location); return; }
    if (r->status != 200) { respond("HTTP/1.1 %u Error\r\nContent-Length: 0\r\n\r\n", r->status); return; }
    bool package = strstr(path, ".cup") != NULL;
    size_t from = 0;
    if (S.range_from >= 0 && S.range != RANGE_IGNORE) {
        if ((size_t)S.range_from >= r->size) { respond("HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */%zu\r\nContent-Length: 0\r\n\r\n", r->size); return; }
        from = S.range == RANGE_WRONG ? 0 : (size_t)S.range_from;
        if (S.range == RANGE_CUSTOM)
            respond("HTTP/1.1 206 Partial Content\r\n%sContent-Length: %zu\r\n\r\n", S.range_head, r->size - from);
        else
            respond("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes %zu-%zu/%zu\r\nContent-Length: %zu\r\nContent-Type: application/octet-stream\r\n\r\n",
                    from, r->size - 1, r->size, r->size - from);
    } else if (S.chunked && !package) {
        respond("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Type: text/plain\r\n\r\n");
        for (size_t at = 0; at < r->size; at += 100) {
            size_t k = r->size - at < 100 ? r->size - at : 100;
            respond("%zx\r\n", k); body(r->data + at, k); respond("\r\n");
        }
        respond("0\r\n\r\n");
        return;
    } else respond("HTTP/1.1 200 OK\r\nContent-Length: %zu\r\nContent-Type: application/octet-stream\r\n\r\n", r->size);
    size_t n = r->size - from;
    if (package && S.cut_after && S.cuts_left) { S.cuts_left--; if (n > S.cut_after) n = S.cut_after; }
    body(r->data + from, n);
}
static uint64_t t_now(void *c) { (void)c; return S.now; }
static int64_t t_utc(void *c) { (void)c; return S.utc; }
static bool t_online(void *c) { (void)c; return S.online; }
static int t_open(void *c, const struct update_url *u, uint64_t end)
{
    (void)c; (void)end;
    if (!S.online) return -OTA_OFFLINE;
    if (S.open_budget && S.requests >= S.open_budget) return -OTA_CONNECTION;
    if (S.open_status) return S.open_status;
    S.requests++; S.open = true; S.req_len = 0; S.resp_len = S.resp_at = 0;
    CHECK(u->host[0] != 0);
    return 0;
}
static long t_send(void *c, const void *d, size_t n, uint64_t end)
{
    (void)c; (void)end;
    CHECK(S.open);
    if (S.req_len + n >= sizeof(S.req)) return -OTA_PROTOCOL;
    memcpy(S.req + S.req_len, d, n); S.req_len += n; S.req[S.req_len] = 0;
    if (strstr(S.req, "\r\n\r\n")) build_response();
    return (long)n;
}
static long t_recv(void *c, void *d, size_t cap, uint64_t end)
{
    (void)c; (void)end;
    S.now += 5;
    size_t left = S.resp_len - S.resp_at, k = left < 3000 ? left : 3000;
    if (k > cap) k = cap;
    memcpy(d, S.resp + S.resp_at, k); S.resp_at += k;
    return (long)k;
}
static void t_close(void *c) { (void)c; S.open = false; }
static int t_disk_free(void *c, uint64_t *bytes) { (void)c; if (!S.disk_known) return -ENOSYS; *bytes = S.disk_free; return 0; }
static char log_text[8192];
static void t_log(void *c, const char *line)
{
    (void)c;
    CHECK(!strstr(line, "http://") && !strstr(line, "https://"));   /* no URLs in the records */
    size_t n = strlen(log_text);
    snprintf(log_text + n, sizeof(log_text) - n, "%s\n", line);
}
static const struct ota_io IO = { .ctx = 0, .now_ms = t_now, .utc = t_utc, .online = t_online, .open = t_open, .send = t_send,
                                  .recv = t_recv, .close = t_close, .cache = kernel, .log = t_log, .disk_free = t_disk_free };

/* ---- the agent's platform (ota_native.h) for agent.c ---- */
static struct update_config A_cfg; static struct ota_local A_local; static bool A_admin, A_pending;
static struct { unsigned count; char summary[80], body[DESK_NOTIFY_BODY_MAX + 1], key[24]; } N;
void ota_native_config(struct update_config *out) { *out = A_cfg; }
int ota_native_local(struct ota_local *out) { *out = A_local; return 0; }
bool ota_native_admin(void) { return A_admin; }
void ota_native_log(const char *line) { t_log(0, line); }
struct ota_native *ota_native_open(volatile int *c, void (*p)(void *, uint32_t, uint32_t), void *x) { (void)c; (void)p; (void)x; return (struct ota_native *)&IO; }
const struct ota_io *ota_native_io(struct ota_native *n) { (void)n; return &IO; }
void ota_native_close(struct ota_native *n) { (void)n; }
int ota_native_last_feed(char *t, size_t c, size_t *b, int64_t *u) { (void)t; (void)c; (void)b; (void)u; return -ENOENT; }
int ciuki_update(struct ciuki_update_job *j) { memset(j, 0, sizeof(*j)); if (A_pending) j->flags = CIUKI_UPDATE_FLAG_PENDING; return 0; }
int desk_notify_messages(const struct desk_notify_request *r, struct ciuki_message out[DESK_NOTIFY_MESSAGES])
{
    (void)out; N.count++;
    snprintf(N.summary, sizeof(N.summary), "%s", r->summary); snprintf(N.body, sizeof(N.body), "%s", r->body);
    snprintf(N.key, sizeof(N.key), "%s", r->action_count ? r->action_key[0] : "");
    CHECK(!strcmp(r->app, "CiukiOS Update") && r->action_count == 1);
    return 1;
}
int ciuki_channel_send(int fd, const struct ciuki_message *m, uint32_t f) { (void)fd; (void)m; (void)f; return 0; }

/* ---- the synthetic release ---- */
#define ID_A "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define ID_B "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
#define ID_T "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"
#define ID_U "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd"
#define DOS_BASE "1111111111111111111111111111111111111111111111111111111111111111"
#define DOS_GAMES "2222222222222222222222222222222222222222222222222222222222222222"
#define PKG_BYTES 100000u
static uint8_t pkg_base[PKG_BYTES], pkg_games[PKG_BYTES + 77], pkg_b[5000], bad_copy[PKG_BYTES];
static char feed[8192], feed_old[8192]; static size_t feed_n, feed_old_n;
static uint8_t sig[4], sig_old[4], sig_bad[4];
static size_t make_feed(char *out, size_t cap, unsigned sequence, const char *channel, const char *expires)
{
    char hb[65], hg[65], hbb[65];
    hexof(pkg_base, sizeof(pkg_base), hb); hexof(pkg_games, sizeof(pkg_games), hg); hexof(pkg_b, sizeof(pkg_b), hbb);
    int n = snprintf(out, cap,
        "format=1\nchannel=%s\nsequence=%u\nissued=2026-12-25T10:00:00Z\nexpires=%s\n"
        "package=1\nfrom_identity=" ID_A "\nfrom_version=1.0 Beta 1\nedition=base\ndos_sha256=" DOS_BASE "\nto_identity=" ID_T "\n"
        "version=1.0 Beta 3\nurl=packages/ciukios-1.0-beta-3-from-1.0-beta-1-base.cup\nsize=%u\nsha256=%s\nrestart=restart\n"
        "notes_it=notes/1.0-beta-3-it.html\nnotes_en=notes/1.0-beta-3-en.html\nfree_space=9000000\n"
        "package=2\nfrom_identity=" ID_A "\nfrom_version=1.0 Beta 1\nedition=games\ndos_sha256=" DOS_GAMES "\nto_identity=" ID_U "\n"
        "version=1.0 Beta 3\nurl=packages/ciukios-1.0-beta-3-from-1.0-beta-1-games.cup\nsize=%u\nsha256=%s\nrestart=restart\n"
        "notes_it=notes/1.0-beta-3-it.html\nnotes_en=notes/1.0-beta-3-en.html\nfree_space=9000000\n"
        "package=3\nfrom_identity=" ID_B "\nfrom_version=1.0 Beta 2\nedition=base\nto_identity=" ID_T "\n"
        "version=1.0 Beta 3\nurl=packages/ciukios-1.0-beta-3-from-1.0-beta-2-base.cup\nsize=%u\nsha256=%s\nrestart=live\n"
        "notes_it=notes/1.0-beta-3-it.html\nnotes_en=notes/1.0-beta-3-en.html\nfree_space=9000000\n",
        channel, sequence, expires, PKG_BYTES, hb, PKG_BYTES + 77u, hg, (unsigned)sizeof(pkg_b), hbb);
    assert(n > 0 && (size_t)n < cap);
    return (size_t)n;
}
static void sign_feed(const char *f, size_t n, uint8_t out[4])
{
    uint8_t *m = malloc(UPDATE_FEED_DOMAIN_BYTES + n); memcpy(m, UPDATE_FEED_DOMAIN, UPDATE_FEED_DOMAIN_BYTES); memcpy(m + UPDATE_FEED_DOMAIN_BYTES, f, n);
    uint8_t h[32]; sha256(m, UPDATE_FEED_DOMAIN_BYTES + n, h); memcpy(out, h, 4); free(m);
}
static struct update_config cfg;
static void reset_world(void)
{
    clear(); memset(&K, 0, sizeof(K)); K.free_bytes = 1ull << 32; snprintf(K.channel, sizeof(K.channel), "beta");
    free(S.resp); memset(&S, 0, sizeof(S));
    S.online = true; S.now = 1000; S.utc = 1799000000;   /* 2027-01-03 */
    serve("/updates/beta/feed.txt", feed, feed_n); serve("/updates/beta/feed.sig", sig, 4);
    serve("/updates/beta/packages/ciukios-1.0-beta-3-from-1.0-beta-1-base.cup", pkg_base, sizeof(pkg_base));
    serve("/updates/beta/packages/ciukios-1.0-beta-3-from-1.0-beta-1-games.cup", pkg_games, sizeof(pkg_games));
    serve("/updates/beta/packages/ciukios-1.0-beta-3-from-1.0-beta-2-base.cup", pkg_b, sizeof(pkg_b));
    log_text[0] = 0;
    update_config_defaults(&cfg);
    snprintf(cfg.feed, sizeof(cfg.feed), "https://ciukios.com/updates");
}
static struct ota_local computer(const char *identity, const char *dos)
{
    struct ota_local l; memset(&l, 0, sizeof(l));
    snprintf(l.identity, 65, "%s", identity); snprintf(l.dos_sha256, 65, "%s", dos ? dos : ""); snprintf(l.version, 48, "1.0 Beta 0");
    memcpy(M_identity, l.identity, 65); memcpy(M_dos, l.dos_sha256, 65);
    return l;
}

static void test_urls(void)
{
    struct update_config c; update_config_defaults(&c);
    char t[200];
    CHECK(ota_url_text(&c, "feed.txt", t, sizeof(t)) && !strcmp(t, "https://ciukios.com/updates/beta/feed.txt"));
    struct update_url u;
    CHECK(ota_url(&c, "packages/x.cup", &u) && u.https && u.port == 443 && !strcmp(u.host, "ciukios.com") && !strcmp(u.path, "/updates/beta/packages/x.cup"));
    CHECK(!ota_url(&c, "../x.cup", &u) && !ota_url(&c, "/x.cup", &u));
    snprintf(c.feed, sizeof(c.feed), "http://10.0.2.2:8080/mirror/");
    CHECK(ota_url(&c, "feed.sig", &u) && !u.https && u.port == 8080 && !strcmp(u.path, "/mirror/beta/feed.sig"));
    char z[21]; ota_utc_text(0, z); CHECK(!strcmp(z, "1970-01-01T00:00:00Z"));
    ota_utc_text(1798740000, z); CHECK(!strcmp(z, "2026-12-31T18:00:00Z"));
    ota_utc_text(1709164800, z); CHECK(!strcmp(z, "2024-02-29T00:00:00Z"));
    struct update_feed_record r; memset(&r, 0, sizeof(r)); snprintf(r.url, sizeof(r.url), "packages/a.cup");
    CHECK(!strcmp(ota_package_name(&r), "a.cup"));
    for (unsigned s = 0; s < OTA_STATUS_COUNT; s++) CHECK(ota_status_word((enum ota_status)s)[0] != 0);
}
static void test_check(void)
{
    struct ota_check *c = calloc(1, sizeof(*c));
    /* up to date: the installed identity is a target */
    reset_world();
    struct ota_local up = computer(ID_T, DOS_BASE);
    CHECK(ota_check(&IO, &cfg, &up, c) == OTA_UP_TO_DATE && K.sequence == 5 && !strcmp(c->latest, "1.0 Beta 3"));
    CHECK(!strcmp(S.host, "ciukios.com") && !strcmp(S.path, "/updates/beta/feed.sig") && S.requests == 2);
    CHECK(strstr(log_text, "[update] check channel=beta sequence=5") && strstr(log_text, "result=up-to-date"));
    /* found, by identity and DOS image (the editions share the identity) */
    struct ota_local base = computer(ID_A, DOS_BASE), games = computer(ID_A, DOS_GAMES), b = computer(ID_B, "");
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND && c->record.index == 1 && !strcmp(c->record.edition, "base"));
    CHECK(ota_check(&IO, &cfg, &games, c) == OTA_FOUND && c->record.index == 2 && c->record.size == PKG_BYTES + 77u);
    CHECK(ota_check(&IO, &cfg, &b, c) == OTA_FOUND && c->record.index == 3 && !c->record.restart);
    /* another version or an unknown DOS image: the wrong-version answer */
    struct ota_local other = computer(ID_U "", "");
    other.identity[0] = 'e';
    CHECK(ota_check(&IO, &cfg, &other, c) == OTA_OTHER_VERSION && !strcmp(c->needs, "1.0 Beta 1, 1.0 Beta 2"));
    struct ota_local strange = computer(ID_A, "3333333333333333333333333333333333333333333333333333333333333333");
    CHECK(ota_check(&IO, &cfg, &strange, c) == OTA_OTHER_VERSION);
    /* chunked framing */
    reset_world(); S.chunked = true;
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    /* no network: nothing is sent */
    reset_world(); S.online = false;
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_OFFLINE && S.requests == 0 && K.feeds == 0 && strstr(log_text, "result=offline"));
    /* expired: refused before the kernel records anything */
    reset_world(); S.utc = 1900000000;
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_EXPIRED && K.feeds == 0 && K.sequence == 0);
    /* bad signature; a signature over the bare feed */
    reset_world(); serve("/updates/beta/feed.sig", sig_bad, 4);
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_BAD_SIGNATURE && K.sequence == 0);
    uint8_t bare[4]; uint8_t h[32]; sha256(feed, feed_n, h); memcpy(bare, h, 4);
    reset_world(); serve("/updates/beta/feed.sig", bare, 4);
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_BAD_SIGNATURE);
    /* a replayed older feed after a newer one */
    reset_world();
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND && K.sequence == 5);
    serve("/updates/beta/feed.txt", feed_old, feed_old_n); serve("/updates/beta/feed.sig", sig_old, 4);
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_OLD_FEED && K.sequence == 5 && strstr(c->reason, "older"));
    /* malformed text; another channel */
    reset_world(); static char broken[8192]; memcpy(broken, feed, feed_n); broken[3] = 'X';
    serve("/updates/beta/feed.txt", broken, feed_n);
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_BAD_FEED && K.feeds == 0);
    reset_world(); static char other_channel[8192]; static uint8_t other_sig[4];
    size_t on = make_feed(other_channel, sizeof(other_channel), 9, "stable", "2027-03-25T10:00:00Z"); sign_feed(other_channel, on, other_sig);
    serve("/updates/beta/feed.txt", other_channel, on); serve("/updates/beta/feed.sig", other_sig, 4);
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_BAD_FEED && K.feeds == 0);
    /* HTTP errors and a redirect */
    reset_world(); route("/updates/beta/feed.txt")->status = 500;
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_HTTP && c->http == 500);
    reset_world(); route("/updates/beta/feed.txt")->status = 301;
    snprintf(route("/updates/beta/feed.txt")->location, 160, "https://mirror.example/updates/beta/feed2.txt");
    serve("/updates/beta/feed2.txt", feed, feed_n);
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    /* Guest: the kernel refuses the feed */
    reset_world(); K.guest = true;
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_DENIED);
    free(c);
    printf("PASS ota check: up to date, found per identity and DOS image, wrong version, chunked, offline, expired, signatures, replay, malformed, channel, HTTP, redirect, Guest\n");
}
static void test_download(void)
{
    struct ota_check *c = calloc(1, sizeof(*c)); struct ciuki_update_cache st; char reason[96];
    struct ota_local base = computer(ID_A, DOS_BASE);
    /* found and downloaded, in 32 KB writes */
    reset_world();
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_OK && K.complete && !memcmp(K.data, pkg_base, PKG_BYTES));
    CHECK(S.range_from == -1 && K.writes == 4 && ota_cached(&IO, &cfg, &c->record, &st));
    CHECK(strstr(log_text, "[update] download package=ciukios-1.0-beta-3-from-1.0-beta-1-base.cup held=100000 size=100000 result=ok"));
    /* again: nothing is fetched */
    unsigned before = S.requests;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_OK && S.requests == before);
    /* interrupted, then resumed with Range from the held count (206) */
    reset_world(); S.cut_after = 40000; S.cuts_left = 10;
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    S.open_budget = S.requests + 1;              /* the reconnection fails: the network went away */
    enum ota_status s = ota_download(&IO, &cfg, &c->record, &st, reason);
    CHECK(s == OTA_CONNECTION && !K.complete && K.held == 40000);
    CHECK(strstr(log_text, "held=40000 size=100000 result=connection") != NULL);
    uint32_t held = K.held;
    S.cuts_left = 0; S.open_budget = 0;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_OK && K.complete && S.range_from == (long)held);
    CHECK(!memcmp(K.data, pkg_base, PKG_BYTES));
    /* the same with a server that ignores Range: 200, the held prefix is skipped */
    reset_world(); S.cut_after = 50000; S.cuts_left = 1;
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_OK);   /* resumed within the call (bytes came) */
    reset_world(); S.cut_after = 50000; S.cuts_left = 1; S.range = RANGE_IGNORE;
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_OK && K.complete && !memcmp(K.data, pkg_base, PKG_BYTES));
    /* a 206 that does not start at the held offset is refused; the cache keeps its prefix */
    reset_world(); S.cut_after = 30000; S.cuts_left = 1;
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    S.range = RANGE_WRONG;
    s = ota_download(&IO, &cfg, &c->record, &st, reason);
    CHECK(s == OTA_PROTOCOL && K.held == 30000 && !K.complete);
    S.range = RANGE_HONOR;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_OK && !memcmp(K.data, pkg_base, PKG_BYTES));
    /* 416 (the server's file is shorter than what is cached): start over once */
    reset_world();
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    struct ciuki_update_cache job; memset(&job, 0, sizeof(job)); job.action = CIUKI_UPDATE_CACHE_BEGIN; job.total = c->record.size;
    snprintf(job.sha256, 65, "%s", c->record.sha256); snprintf(job.name, 64, "%s", ota_package_name(&c->record));
    snprintf(job.channel, sizeof(job.channel), "beta");
    CHECK(!kernel(0, &job, 0));
    K.held = PKG_BYTES - 1; memcpy(K.data, pkg_base, K.held);
    serve("/updates/beta/packages/ciukios-1.0-beta-3-from-1.0-beta-1-base.cup", pkg_base, 1000);   /* now short: 416 */
    s = ota_download(&IO, &cfg, &c->record, &st, reason);
    CHECK(K.clears == 1 && s == OTA_PROTOCOL);   /* the restart fetched 1000 bytes: not the size the feed gives */
    /* a whole but unverified download (a cut during the kernel's check) is checked with an empty write */
    reset_world();
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    CHECK(!kernel(0, &job, 0)); memcpy(K.data, pkg_base, PKG_BYTES); K.held = PKG_BYTES;
    unsigned requests = S.requests;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_OK && K.complete && S.requests == requests);
    /* hash mismatch: the kernel removes the download */
    reset_world(); memcpy(bad_copy, pkg_base, PKG_BYTES); bad_copy[PKG_BYTES / 2] ^= 0x40;
    serve("/updates/beta/packages/ciukios-1.0-beta-3-from-1.0-beta-1-base.cup", bad_copy, PKG_BYTES);
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_DAMAGED && !K.selected && strstr(reason, "removed"));
    CHECK(strstr(log_text, "result=damaged"));
    /* a server that sends more than the feed says */
    reset_world(); static uint8_t longer[PKG_BYTES + 10]; memcpy(longer, pkg_base, PKG_BYTES);
    serve("/updates/beta/packages/ciukios-1.0-beta-3-from-1.0-beta-1-base.cup", longer, sizeof(longer));
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_PROTOCOL && !K.complete);
    /* no space, offline, busy (an installation runs), 404 */
    reset_world(); CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    K.free_bytes = 1000;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_NO_SPACE && strstr(reason, "space"));
    K.free_bytes = 1ull << 32; S.online = false;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_OFFLINE);
    S.online = true; K.busy = true;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_BUSY);
    K.busy = false; route("/updates/beta/packages/ciukios-1.0-beta-3-from-1.0-beta-1-base.cup")->status = 404;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_HTTP);
    free(c);
    printf("PASS ota download: complete, resume 206, ignore-Range 200, wrong 206, 416, unverified whole, hash mismatch, overlong, space, offline, busy, 404\n");
}
static void test_agent(void)
{
    struct ota_schedule s = {.logon_ms = 1000, .failed_ms = 0, .last_check_utc = -1};
    /* the schedule */
    CHECK(!ota_due(&s, UPDATE_AUTO_DOWNLOAD, true, 1000 + OTA_FIRST_CHECK_MS - 1, 1799000000));
    CHECK(ota_due(&s, UPDATE_AUTO_DOWNLOAD, true, 1000 + OTA_FIRST_CHECK_MS, 1799000000));
    CHECK(!ota_due(&s, UPDATE_AUTO_DOWNLOAD, false, 1000 + OTA_FIRST_CHECK_MS, 1799000000));
    CHECK(!ota_due(&s, UPDATE_AUTO_OFF, true, 1000 + OTA_FIRST_CHECK_MS, 1799000000));
    CHECK(ota_due(&s, UPDATE_AUTO_NOTIFY, true, 1000 + OTA_FIRST_CHECK_MS, 1799000000));
    s.last_check_utc = 1799000000;
    CHECK(!ota_due(&s, UPDATE_AUTO_DOWNLOAD, true, 10000000, 1799000000 + OTA_INTERVAL_S - 1));
    CHECK(ota_due(&s, UPDATE_AUTO_DOWNLOAD, true, 10000000, 1799000000 + OTA_INTERVAL_S));
    CHECK(ota_due(&s, UPDATE_AUTO_DOWNLOAD, true, 10000000, 1799000000 - 2 * (int64_t)OTA_INTERVAL_S));   /* clock set back */
    s.last_check_utc = -1; s.failed_ms = 9000000;
    CHECK(!ota_due(&s, UPDATE_AUTO_DOWNLOAD, true, 9000000 + OTA_RETRY_MS - 1, 1799000000));
    CHECK(ota_due(&s, UPDATE_AUTO_DOWNLOAD, true, 9000000 + OTA_RETRY_MS, 1799000000));
    CHECK(ota_agent_step(UPDATE_AUTO_DOWNLOAD, OTA_FOUND, false, false) == OTA_STEP_DOWNLOAD);
    CHECK(ota_agent_step(UPDATE_AUTO_NOTIFY, OTA_FOUND, false, false) == OTA_STEP_NOTIFY_AVAILABLE);
    CHECK(ota_agent_step(UPDATE_AUTO_NOTIFY, OTA_FOUND, true, false) == OTA_STEP_NOTIFY_READY);
    CHECK(ota_agent_step(UPDATE_AUTO_OFF, OTA_FOUND, true, false) == OTA_STEP_NOTHING);
    CHECK(ota_agent_step(UPDATE_AUTO_DOWNLOAD, OTA_FOUND, false, true) == OTA_STEP_NOTHING);
    CHECK(ota_agent_step(UPDATE_AUTO_DOWNLOAD, OTA_UP_TO_DATE, false, false) == OTA_STEP_NOTHING);

    /* the agent's turn (agent.c) with each setting */
    notify_fd = 9;
    const unsigned modes[] = {UPDATE_AUTO_DOWNLOAD, UPDATE_AUTO_NOTIFY, UPDATE_AUTO_OFF};
    for (unsigned admin = 0; admin < 2; admin++) for (unsigned m = 0; m < 3; m++) {
        reset_world(); A_cfg = cfg; A_cfg.automatic = modes[m]; A_local = computer(ID_A, DOS_BASE); A_admin = admin; A_pending = false;
        memset(&N, 0, sizeof(N)); told_kind = 0; told_version[0] = 0;
        struct ota_schedule t = {.logon_ms = 0, .failed_ms = 0, .last_check_utc = -1};
        S.now = 60000;                                   /* one minute after logon: not yet */
        agent_turn(&t, &IO);
        CHECK(S.requests == 0 && N.count == 0);
        S.now = OTA_FIRST_CHECK_MS + 1000;
        agent_turn(&t, &IO);
        if (modes[m] == UPDATE_AUTO_OFF) { CHECK(S.requests == 0 && N.count == 0); continue; }
        CHECK(t.last_check_utc == S.utc);
        if (modes[m] == UPDATE_AUTO_DOWNLOAD) {
            CHECK(K.complete && N.count == 1 && !strcmp(N.summary, "Updates are ready to install") && !strcmp(N.key, "update:install"));
            CHECK(admin ? strstr(N.body, "Click Install") != NULL : strstr(N.body, "An administrator must install it") != NULL);
        } else {
            CHECK(!K.selected && N.count == 1 && !strcmp(N.summary, "Updates are available") && !strcmp(N.key, "update:download"));
        }
        /* the same turn again a minute later: not due, nothing repeated */
        unsigned requests = S.requests, count = N.count;
        S.now += 60000; agent_turn(&t, &IO);
        CHECK(S.requests == requests && N.count == count);
        /* a day later: checked again; the same version is not announced twice */
        S.utc += OTA_INTERVAL_S; agent_turn(&t, &IO);
        CHECK(S.requests > requests && N.count == count);
    }
    /* a staged package waits for its restart: no download, no notice */
    reset_world(); A_cfg = cfg; A_local = computer(ID_A, DOS_BASE); A_admin = true; A_pending = true;
    memset(&N, 0, sizeof(N)); told_kind = 0;
    struct ota_schedule t = {.logon_ms = 0, .failed_ms = 0, .last_check_utc = -1}; S.now = OTA_FIRST_CHECK_MS;
    agent_turn(&t, &IO);
    CHECK(!K.selected && N.count == 0);
    /* up to date with an old download left: removed */
    reset_world(); A_pending = false; A_local = computer(ID_T, DOS_BASE);
    /* (an earlier version's download: the model selects it directly, as the feed no longer offers it) */
    K.selected = true; K.total = 10; K.data = malloc(10); snprintf(K.sha, 65, "%s", ID_A); snprintf(K.name, 64, "old.cup");
    t = (struct ota_schedule){.logon_ms = 0, .failed_ms = 0, .last_check_utc = -1}; S.now = OTA_FIRST_CHECK_MS;
    agent_turn(&t, &IO);
    CHECK(!K.selected && K.clears == 1);
    /* offline: no attempt, and a failure an hour of quiet */
    reset_world(); A_local = computer(ID_A, DOS_BASE); S.online = false;
    t = (struct ota_schedule){.logon_ms = 0, .failed_ms = 0, .last_check_utc = -1}; S.now = OTA_FIRST_CHECK_MS;
    agent_turn(&t, &IO); CHECK(S.requests == 0 && t.failed_ms == 0);
    S.online = true; route("/updates/beta/feed.txt")->status = 503;
    uint64_t started = S.now;
    agent_turn(&t, &IO); CHECK(S.requests == 1 && t.failed_ms == started);
    route("/updates/beta/feed.txt")->status = 200;
    S.now += 60000; agent_turn(&t, &IO); CHECK(S.requests == 1);
    S.now += OTA_RETRY_MS; agent_turn(&t, &IO); CHECK(S.requests > 1 && K.complete);
    /* a Guest's session: the kernel refuses the feed, the agent stops */
    reset_world(); A_local = computer(ID_A, DOS_BASE); K.guest = true; memset(&N, 0, sizeof(N));
    t = (struct ota_schedule){.logon_ms = 0, .failed_ms = 0, .last_check_utc = -1}; S.now = OTA_FIRST_CHECK_MS;
    CHECK(!agent_turn(&t, &IO) && N.count == 0 && !K.selected);
    printf("PASS ota agent: schedule, steps, three settings x administrator/standard user, pending, stale cache, offline and retry, Guest\n");
}

/* ---- round 2 ---- */
static void test_round2(void)
{
    struct ota_check *c = calloc(1, sizeof(*c)), *newer = calloc(1, sizeof(*newer));
    struct ciuki_update_cache st; char reason[96]; uint64_t needed = 0;
    struct ota_local base = computer(ID_A, DOS_BASE);
    CHECK(!strcmp(ota_status_word(OTA_CLOCK), "clock") && !strcmp(ota_status_word(OTA_NOT_OFFERED), "not-offered"));
    /* the clock cannot be read: reported, nothing fetched, no feed recorded (no silent skip of the expiry) */
    reset_world(); S.utc = -1;
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_CLOCK && S.requests == 0 && K.feeds == 0 && strstr(c->reason, "date and time"));
    CHECK(strstr(log_text, "[update] check channel=beta result=clock") != NULL);
    /* a TLS refusal for the date travels as OTA_CLOCK from the transport (ota_native.c tls_failure) */
    /* redirects: an absolute path on the same host; a scheme-relative or relative reference and https to http are not followed */
    reset_world(); route("/updates/beta/feed.txt")->status = 301;
    snprintf(route("/updates/beta/feed.txt")->location, 160, "/mirror/beta/feed.txt");
    serve("/mirror/beta/feed.txt", feed, feed_n);
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND && !strcmp(S.host, "ciukios.com"));
    const char *refused[] = { "//evil.example/updates/beta/feed.txt", "feed2.txt", "http://ciukios.com/updates/beta/feed2.txt",
                              "/updates/beta/feed2.txt?x=1", "ftp://ciukios.com/feed.txt" };
    for (unsigned i = 0; i < sizeof(refused) / sizeof(*refused); i++) {
        reset_world(); route("/updates/beta/feed.txt")->status = 301;
        snprintf(route("/updates/beta/feed.txt")->location, 160, "%s", refused[i]);
        serve("/updates/beta/feed2.txt", feed, feed_n);
        CHECK(ota_check(&IO, &cfg, &base, c) == OTA_HTTP && c->http == 301 && S.requests == 1);
    }
    /* a plain http mirror may redirect to an absolute path with its port */
    reset_world(); snprintf(cfg.feed, sizeof(cfg.feed), "http://10.0.2.2:8080/updates");
    route("/updates/beta/feed.txt")->status = 301; snprintf(route("/updates/beta/feed.txt")->location, 160, "/m/feed.txt");
    serve("/m/feed.txt", feed, feed_n);
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND && !strcmp(S.host, "10.0.2.2:8080"));
    /* a test channel only when this computer is set to it: the kernel refuses its feed otherwise */
    reset_world(); snprintf(cfg.channel, sizeof(cfg.channel), "qemu");
    static char qemu_feed[8192]; static uint8_t qemu_sig[4];
    size_t qn = make_feed(qemu_feed, sizeof(qemu_feed), 900, "qemu", "2027-03-25T10:00:00Z"); sign_feed(qemu_feed, qn, qemu_sig);
    serve("/updates/qemu/feed.txt", qemu_feed, qn); serve("/updates/qemu/feed.sig", qemu_sig, 4);
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_BAD_FEED && K.sequence == 0 && strstr(c->reason, "not set to receive"));
    snprintf(K.channel, sizeof(K.channel), "qemu");
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND && K.sequence == 900);
    /* the download of a record the accepted feed no longer offers: refused by the kernel, nothing selected */
    reset_world();
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    static char moved[8192]; static uint8_t moved_sig[4]; static uint8_t pkg_next[PKG_BYTES];
    for (unsigned i = 0; i < PKG_BYTES; i++) pkg_next[i] = (uint8_t)(i * 3 + 2);
    size_t mn = make_feed(moved, sizeof(moved), 6, "beta", "2027-03-25T10:00:00Z");
    char old_hex[65], next_hex[65]; hexof(pkg_base, PKG_BYTES, old_hex); hexof(pkg_next, PKG_BYTES, next_hex);
    char *at = strstr(moved, old_hex); CHECK(at != NULL); if (at) memcpy(at, next_hex, 64);
    sign_feed(moved, mn, moved_sig);
    serve("/updates/beta/feed.txt", moved, mn); serve("/updates/beta/feed.sig", moved_sig, 4);
    CHECK(ota_check(&IO, &cfg, &base, newer) == OTA_FOUND && K.sequence == 6 && !strcmp(newer->record.sha256, next_hex));
    unsigned requests = S.requests;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_NOT_OFFERED && !K.selected && S.requests == requests);
    CHECK(strstr(reason, "does not offer") != NULL);
    /* free space before a download: the feed's free_space less what is held; nothing is fetched without it */
    reset_world(); CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    S.disk_known = true; S.disk_free = c->record.free_space - 1; requests = S.requests;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_NO_SPACE && S.requests == requests && !K.selected);
    CHECK(ota_space_needed(&c->record, st.held) == c->record.free_space && strstr(log_text, "result=no-space"));
    CHECK(ota_space(&IO, &c->record, 0, &needed) == OTA_NO_SPACE && needed == 9000000u);
    S.cut_after = 40000; S.cuts_left = 1; S.open_budget = S.requests + 1; S.disk_free = c->record.free_space;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_CONNECTION && K.held == 40000);
    S.open_budget = 0; S.disk_free = c->record.free_space - 40000;     /* the held bytes are already on drive C: */
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_OK && K.complete);
    S.disk_known = false;                                             /* unknown free space: the kernel decides */
    CHECK(ota_space(&IO, &c->record, 0, &needed) == OTA_OK);
    /* 206 Content-Range (RFC 9110 14.4): one range from the held offset to the last byte of the feed's size;
     * anything else is refused and the held prefix kept */
    reset_world(); S.cut_after = 20000; S.cuts_left = 1; CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    S.open_budget = S.requests + 1;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_CONNECTION && K.held == 20000);
    S.open_budget = 0; S.range = RANGE_CUSTOM;
    const char *ranges[] = { "",                                                       /* no Content-Range */
                             "Content-Range: bytes 20000-99999/100001\r\n",           /* another complete length */
                             "Content-Range: bytes 20000-99998/100000\r\n",           /* not to the end */
                             "Content-Range: bytes 20001-99999/100000\r\n",           /* not from the held offset */
                             "Content-Range: bytes */100000\r\n",                     /* unsatisfied form */
                             "Content-Range: items 20000-99999/100000\r\n",           /* another unit */
                             "Content-Range: bytes 20000-99999/*\r\n",                /* unknown length */
                             "Content-Range: bytes 20000-99999/100000\r\nContent-Type: multipart/byteranges; boundary=x\r\n" };
    for (unsigned i = 0; i < sizeof(ranges) / sizeof(*ranges); i++) {
        snprintf(S.range_head, sizeof(S.range_head), "%s", ranges[i]);
        CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_PROTOCOL && K.held == 20000 && !K.complete);
    }
    snprintf(S.range_head, sizeof(S.range_head), "content-range:   bytes 20000-99999/100000\r\n");   /* field names are case-insensitive */
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_OK && K.complete && S.range_from == 20000);
    CHECK(!memcmp(K.data, pkg_base, PKG_BYTES));
    /* installation by the record shown */
    reset_world(); CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    CHECK(ota_install(&IO, &cfg, &c->record, &st, &needed) == OTA_INTERRUPTED && st.error == -ENOENT && K.stages == 0);
    S.cut_after = 30000; S.cuts_left = 1; S.open_budget = S.requests + 1;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_CONNECTION);
    CHECK(ota_install(&IO, &cfg, &c->record, &st, &needed) == OTA_INTERRUPTED && K.stages == 0);
    S.open_budget = 0;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_OK);
    S.disk_known = true; S.disk_free = c->record.free_space - c->record.size - 1;
    CHECK(ota_install(&IO, &cfg, &c->record, &st, &needed) == OTA_NO_SPACE && needed == c->record.free_space - c->record.size && K.stages == 0);
    CHECK(st.error == -ENOSPC);
    S.disk_free = c->record.free_space - c->record.size;
    K.standard = true;
    CHECK(ota_install(&IO, &cfg, &c->record, &st, &needed) == OTA_DENIED && st.error == -EPERM && K.stages == 0);
    K.standard = false;
    struct ota_local games = computer(ID_A, DOS_GAMES); struct ota_check *g = calloc(1, sizeof(*g));
    CHECK(ota_match(feed, feed_n, &games, g) == OTA_FOUND && g->record.index == 2);
    base = computer(ID_A, DOS_BASE);
    CHECK(ota_install(&IO, &cfg, &g->record, &st, &needed) == OTA_NOT_OFFERED && st.error == -ESTALE && K.stages == 0);
    CHECK(ota_install(&IO, &cfg, &c->record, &st, &needed) == OTA_OK && K.stages == 1 && !strcmp(K.staged_sha, c->record.sha256));
    CHECK(strstr(log_text, "[update] install package=ciukios-1.0-beta-3-from-1.0-beta-1-base.cup result=ok") != NULL);
    /* a stale download: the newer feed offers another package; the complete one is not staged */
    serve("/updates/beta/feed.txt", moved, mn); serve("/updates/beta/feed.sig", moved_sig, 4);
    CHECK(ota_check(&IO, &cfg, &base, newer) == OTA_FOUND);
    CHECK(ota_install(&IO, &cfg, &c->record, &st, &needed) == OTA_NOT_OFFERED && st.error == -ESTALE && K.stages == 1);
    CHECK(strstr(st.reason, "no longer offers") != NULL);
    /* and a standard user may now clear it; an offered complete one stays */
    K.standard = true;
    struct ciuki_update_cache clr; memset(&clr, 0, sizeof(clr)); clr.action = CIUKI_UPDATE_CACHE_CLEAR;
    CHECK(!kernel(0, &clr, 0) && !K.selected);
    free(g);
    /* the agent: a wrong clock waits the normal 24 hours, not the hourly retry */
    struct ota_schedule t = {.logon_ms = 0, .failed_ms = 0, .last_check_utc = -1};
    ota_schedule_failed(&t, OTA_HTTP, 5000); CHECK(t.failed_ms == 5000 && t.retry_ms == OTA_RETRY_MS);
    ota_schedule_failed(&t, OTA_CLOCK, 0); CHECK(t.failed_ms == 1 && t.retry_ms == (uint64_t)OTA_INTERVAL_S * 1000u);
    notify_fd = 9;
    reset_world(); A_cfg = cfg; A_local = computer(ID_A, DOS_BASE); A_admin = true; A_pending = false;
    memset(&N, 0, sizeof(N)); told_kind = 0; told_version[0] = 0;
    t = (struct ota_schedule){.logon_ms = 0, .failed_ms = 0, .last_check_utc = -1};
    S.utc = -1; S.now = OTA_FIRST_CHECK_MS;
    agent_turn(&t, &IO);
    CHECK(S.requests == 0 && t.failed_ms == OTA_FIRST_CHECK_MS && t.retry_ms == (uint64_t)OTA_INTERVAL_S * 1000u);
    S.now += OTA_RETRY_MS; agent_turn(&t, &IO); CHECK(strstr(log_text, "result=clock") && K.feeds == 0);
    unsigned clocks = 0; for (const char *p = log_text; (p = strstr(p, "result=clock")); p++) clocks++;
    CHECK(clocks == 1);                                                 /* not retried after an hour */
    S.utc = 1799000000; S.now = OTA_FIRST_CHECK_MS + (uint64_t)OTA_INTERVAL_S * 1000u;
    agent_turn(&t, &IO); CHECK(K.complete && t.retry_ms == 0 && N.count == 1);
    /* ota_native.c's reading of a TLS failure (ota_tls.h): the clock's are OTA_CLOCK, never skipped; a
     * certificate outside its validity is the server's until the date check (round 3, test_round3) says otherwise */
    CHECK(ota_tls_failure(CIUKI_TLS_CLOCK, 0) == -OTA_CLOCK && ota_tls_failure(CIUKI_TLS_DATE, 0) == -OTA_CERTIFICATE);
    CHECK(ota_tls_failure(CIUKI_TLS_PROTOCOL, BR_ERR_X509_EXPIRED) == -OTA_CERTIFICATE);
    CHECK(ota_tls_failure(CIUKI_TLS_PROTOCOL, BR_ERR_X509_TIME_UNKNOWN) == -OTA_CLOCK);
    CHECK(ota_tls_failure(CIUKI_TLS_CERT, BR_ERR_X509_NOT_TRUSTED) == -OTA_TLS);
    CHECK(ota_tls_failure(CIUKI_TLS_HOST, BR_ERR_X509_BAD_SERVER_NAME) == -OTA_TLS);
    CHECK(ota_tls_failure(CIUKI_TLS_PROTOCOL, BR_ERR_BAD_VERSION) == -OTA_TLS);
    CHECK(ota_tls_failure(CIUKI_TLS_ENTROPY, 0) == -OTA_TLS && ota_tls_failure(CIUKI_TLS_NOT_READY, 0) == -OTA_TLS);
    free(c); free(newer);
    printf("PASS ota round 2: clock reported (check, agent 24 h, TLS clock and certificate dates), redirects (absolute path, no downgrade), configured test channel, "
           "not-offered download, free space before download and install, 206 Content-Range forms, install by the record shown (incomplete, space, "
           "standard user, other record, stale), standard user's clear of a stale download\n");
}

/* ---- round 3 ---- */
/* A DER certificate shell with the given validity (RFC 5280 4.1: only the walk to Validity matters to the
 * client's date check; nothing is signed). tag 0x17 UTCTime, 0x18 GeneralizedTime. pad stretches the
 * issuer so that the lengths take the long form. */
static size_t der_put(uint8_t *out, unsigned tag, const uint8_t *v, size_t n)
{
    size_t at = 0; out[at++] = (uint8_t)tag;
    if (n < 128) out[at++] = (uint8_t)n;
    else if (n < 256) { out[at++] = 0x81; out[at++] = (uint8_t)n; }
    else { out[at++] = 0x82; out[at++] = (uint8_t)(n >> 8); out[at++] = (uint8_t)n; }
    memmove(out + at, v, n);
    return at + n;
}
static size_t der_cert(uint8_t *out, unsigned t0, const char *nb, unsigned t1, const char *na, size_t pad)
{
    static uint8_t tbs[2048], body[2048], part[1024]; size_t tn = 0, n;
    static const uint8_t version[] = {0x02, 0x01, 0x02}, alg[] = {0x06, 0x03, 0x2a, 0x03, 0x04};
    tn += der_put(tbs + tn, 0xa0, version, sizeof(version));
    tn += der_put(tbs + tn, 0x02, (const uint8_t *)"\x01\x23", 2);
    tn += der_put(tbs + tn, 0x30, alg, sizeof(alg));
    memset(part, 'x', pad); n = der_put(body, 0x0c, part, pad);
    tn += der_put(tbs + tn, 0x30, body, n);                                   /* issuer */
    n = der_put(part, t0, (const uint8_t *)nb, strlen(nb)); n += der_put(part + n, t1, (const uint8_t *)na, strlen(na));
    tn += der_put(tbs + tn, 0x30, part, n);                                   /* validity */
    tn += der_put(tbs + tn, 0x30, alg, sizeof(alg));                          /* subject (shape only) */
    n = der_put(body, 0x30, tbs, tn);
    n += der_put(body + n, 0x30, alg, sizeof(alg));
    n += der_put(body + n, 0x03, (const uint8_t *)"\x00\x01", 2);
    return der_put(out, 0x30, body, n);
}
static void test_round3(void)
{
    struct ota_check *c = calloc(1, sizeof(*c)); struct ciuki_update_cache st; char reason[96], out[65]; uint64_t needed = 0;
    /* finding 1: UNIFIED.SHA folded first, then checked, the kernel's reading (update_feed_dos_sha) */
    static const char lower[] = "ab12cd34ef56ab12cd34ef56ab12cd34ef56ab12cd34ef56ab12cd34ef560fa9";
    char upper[80], mixed[80];
    for (unsigned i = 0; i < 64; i++) { upper[i] = (char)(lower[i] >= 'a' ? lower[i] - 32 : lower[i]); mixed[i] = (char)(i & 1 ? upper[i] : lower[i]); }
    memcpy(upper + 64, "\r\n", 3); mixed[64] = '\n'; mixed[65] = 0;
    CHECK(update_feed_dos_sha(upper, 66, out) && !strcmp(out, lower));
    CHECK(update_feed_dos_sha(mixed, 65, out) && !strcmp(out, lower));
    CHECK(update_feed_dos_sha(lower, 64, out) && !strcmp(out, lower));
    CHECK(!update_feed_dos_sha(upper, 63, out) && !out[0]);                      /* short */
    char bad[65]; memcpy(bad, upper, 64); bad[64] = 0; bad[10] = 'G';
    CHECK(!update_feed_dos_sha(bad, 64, out) && !out[0]);                         /* not hex, any case */
    bad[10] = ' '; CHECK(!update_feed_dos_sha(bad, 64, out) && !out[0]);
    /* an uppercase sidecar matches a record whose dos_sha256 has letters, in the client and the kernel model */
    static char lettered[8192]; static uint8_t lettered_sig[4]; size_t ln = feed_n; memcpy(lettered, feed, feed_n);
    for (char *p = lettered; (p = strstr(p, DOS_BASE)); p += 64) memcpy(p, lower, 64);
    sign_feed(lettered, ln, lettered_sig);
    reset_world(); serve("/updates/beta/feed.txt", lettered, ln); serve("/updates/beta/feed.sig", lettered_sig, 4);
    struct ota_local folded = computer(ID_A, ""); CHECK(update_feed_dos_sha(upper, 66, folded.dos_sha256));
    memcpy(M_dos, folded.dos_sha256, 65);                                         /* the kernel reads the same file */
    CHECK(ota_check(&IO, &cfg, &folded, c) == OTA_FOUND && c->record.index == 1 && !strcmp(c->record.dos_sha256, lower));
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_OK && K.complete);
    struct ota_local unfolded = computer(ID_A, ""); memcpy(unfolded.dos_sha256, upper, 64); unfolded.dos_sha256[64] = 0;
    CHECK(ota_match(lettered, ln, &unfolded, c) != OTA_FOUND);                    /* round 2's reading: no match */

    /* finding 2, client side: EIO from FEED, BEGIN or STAGE is the record of accepted feeds (OTA_RECORD) */
    CHECK(!strcmp(ota_status_word(OTA_RECORD), "record") && !strcmp(ota_status_word(OTA_CERTIFICATE), "certificate"));
    reset_world(); struct ota_local base = computer(ID_A, DOS_BASE);
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    K.damaged = true;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_RECORD && !K.selected && strstr(reason, "damaged"));
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_RECORD && strstr(c->reason, "damaged"));
    CHECK(strstr(log_text, "result=record") != NULL);
    K.damaged = false; CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_OK);
    K.damaged = true;
    CHECK(ota_install(&IO, &cfg, &c->record, &st, &needed) == OTA_RECORD && st.error == -EIO && K.stages == 0);
    K.damaged = false;
    /* Round 4: STAGE refuses a download whose accepted feed has expired by the
     * kernel's clock, or when no accepted feed offers it now (a damaged record
     * whose sequence is readable, until the next check): ESTALE, "check again"
     * (OTA_NOT_OFFERED), never "the download was interrupted" */
    static const char *const stale[] = { "the accepted update feed has expired; check for updates again",
                                         "no accepted update feed offers the download now; check for updates again" };
    for (unsigned i = 0; i < 2; i++) {
        K.stage_stale = stale[i];
        CHECK(ota_install(&IO, &cfg, &c->record, &st, &needed) == OTA_NOT_OFFERED && st.error == -ESTALE && K.stages == 0 &&
              strstr(st.reason, "check for updates again"));
    }
    K.stage_stale = 0;
    CHECK(ota_install(&IO, &cfg, &c->record, &st, &needed) == OTA_OK && K.stages == 1);

    /* finding 5: a certificate date failure is the clock only when the client's own date check says so */
    int64_t nb = update_feed_time_seconds("2027-01-01T00:00:00Z"), na = update_feed_time_seconds("2027-01-08T00:00:00Z");
    CHECK(nb == 1798761600 && na == nb + 7 * 86400 && update_feed_time_seconds("2027-13-01T00:00:00Z") == -1);
    static uint8_t der[4096]; int64_t a = 0, b = 0;
    size_t dn = der_cert(der, 0x17, "270101000000Z", 0x17, "270108000000Z", 4);
    CHECK(ota_x509_validity(der, dn, &a, &b) && a == nb && b == na);
    dn = der_cert(der, 0x17, "270101000000Z", 0x18, "20270108000000Z", 300);   /* long-form lengths, GeneralizedTime */
    CHECK(ota_x509_validity(der, dn, &a, &b) && a == nb && b == na);
    size_t gn = der_cert(der, 0x17, "491231235959Z", 0x17, "500101000000Z", 4);   /* RFC 5280: 49 is 2049, 50 is 1950 */
    CHECK(ota_x509_validity(der, gn, &a, &b) && a == update_feed_time_seconds("2049-12-31T23:59:59Z") && b == -631152000);
    gn = der_cert(der, 0x18, "20500101000000Z", 0x18, "20500102000000Z", 4);
    CHECK(ota_x509_validity(der, gn, &a, &b) && a == update_feed_time_seconds("2050-01-01T00:00:00Z"));
    const char *malformed[][2] = { {"2701010000Z", "270108000000Z"}, {"270101000000", "270108000000Z"}, {"271301000000Z", "270108000000Z"},
                                   {"270101250000Z", "270108000000Z"}, {"27010100000AZ", "270108000000Z"} };
    for (unsigned i = 0; i < sizeof(malformed) / sizeof(*malformed); i++) {
        size_t m = der_cert(der, 0x17, malformed[i][0], 0x17, malformed[i][1], 4);
        CHECK(!ota_x509_validity(der, m, &a, &b));
    }
    dn = der_cert(der, 0x17, "270101000000Z", 0x17, "270108000000Z", 300);
    for (size_t cut = 0; cut < dn; cut += 7) CHECK(!ota_x509_validity(der, cut, &a, &b));   /* every truncation refused */
    der[1] = 0x85; CHECK(!ota_x509_validity(der, dn, &a, &b));                                /* length of 5 bytes */
    CHECK(!ota_x509_validity(NULL, 0, &a, &b));
    dn = der_cert(der, 0x17, "270101000000Z", 0x17, "270108000000Z", 4);
    int64_t known = update_feed_time_seconds("2026-12-25T10:00:00Z");
    CHECK(ota_tls_date(1000, 0, der, dn) == -OTA_CLOCK);                                     /* before 2026 */
    CHECK(ota_tls_date(OTA_TLS_EARLIEST - 1, 0, NULL, 0) == -OTA_CLOCK);
    CHECK(ota_tls_date(known - 1, known, der, dn) == -OTA_CLOCK);                            /* before the last accepted feed */
    CHECK(ota_tls_date(nb - 1, known, der, dn) == -OTA_CLOCK);                               /* before the certificate was issued */
    CHECK(ota_tls_date(na + 1, known, der, dn) == -OTA_CERTIFICATE);                         /* the certificate expired */
    CHECK(ota_tls_date(nb + 3600, known, der, dn) == -OTA_CERTIFICATE);                      /* valid leaf: another certificate of the chain */
    CHECK(ota_tls_date(nb - 1, known, NULL, 0) == -OTA_CERTIFICATE);                         /* no certificate to judge by */
    CHECK(ota_tls_date(nb - 1, known, der, 9) == -OTA_CERTIFICATE);                          /* unreadable: the server's */
    CHECK(ota_tls_date_failure(CIUKI_TLS_DATE, 0) && ota_tls_date_failure(CIUKI_TLS_PROTOCOL, BR_ERR_X509_EXPIRED) &&
          !ota_tls_date_failure(CIUKI_TLS_CLOCK, 0) && !ota_tls_date_failure(CIUKI_TLS_CERT, BR_ERR_X509_NOT_TRUSTED));
    /* the schedule: a server certificate fault takes the normal hourly retry, a wrong clock 24 hours */
    struct ota_schedule t = {.logon_ms = 0, .failed_ms = 0, .last_check_utc = -1};
    ota_schedule_failed(&t, OTA_CERTIFICATE, 7000); CHECK(t.failed_ms == 7000 && t.retry_ms == OTA_RETRY_MS);
    ota_schedule_failed(&t, OTA_RECORD, 7000); CHECK(t.retry_ms == OTA_RETRY_MS);
    /* the agent: no balloon for a clock or certificate failure (Windows XP Automatic Updates), the log keeps it */
    notify_fd = 9;
    reset_world(); A_cfg = cfg; A_local = computer(ID_A, DOS_BASE); A_admin = true; A_pending = false;
    memset(&N, 0, sizeof(N)); told_kind = 0; told_version[0] = 0;
    t = (struct ota_schedule){.logon_ms = 0, .failed_ms = 0, .last_check_utc = -1};
    S.open_status = -OTA_CERTIFICATE; S.now = OTA_FIRST_CHECK_MS;
    agent_turn(&t, &IO);
    CHECK(N.count == 0 && t.retry_ms == OTA_RETRY_MS && strstr(log_text, "result=certificate") && K.feeds == 0);
    S.open_status = -OTA_CLOCK; S.now += OTA_RETRY_MS; agent_turn(&t, &IO);
    CHECK(N.count == 0 && t.retry_ms == (uint64_t)OTA_INTERVAL_S * 1000u && strstr(log_text, "result=clock"));
    S.open_status = 0;

    /* finding 7, client side: the stored feed of the offline install path is read like a fetched one */
    struct update_feed_header h;
    int64_t expires = update_feed_time_seconds("2027-03-25T10:00:00Z");
    CHECK(ota_feed_issued(feed, feed_n) == known && ota_feed_issued(feed, feed_n - 1) == -1 && ota_feed_issued(NULL, 0) == -1);
    CHECK(ota_stored_feed(feed, feed_n, "beta", 1799000000, &h, reason) == OTA_OK && h.sequence == 5 && !reason[0]);
    CHECK(ota_stored_feed(feed, feed_n, "beta", expires - 1, &h, reason) == OTA_OK);
    CHECK(ota_stored_feed(feed, feed_n, "beta", expires, &h, reason) == OTA_EXPIRED && strstr(reason, "expired"));
    CHECK(ota_stored_feed(feed, feed_n, "beta", -1, &h, reason) == OTA_CLOCK && strstr(reason, "date and time"));
    CHECK(ota_stored_feed(feed, feed_n, "qemu", 1799000000, &h, reason) == OTA_BAD_FEED && strstr(reason, "another channel"));
    CHECK(ota_stored_feed(feed, feed_n - 1, "beta", 1799000000, NULL, reason) == OTA_BAD_FEED);
    CHECK(ota_stored_feed(NULL, 0, "beta", 1799000000, NULL, NULL) == OTA_BAD_FEED);
    free(c);
    printf("PASS ota round 3: UNIFIED.SHA folded then checked (client = kernel), record EIO (check, download, install), "
           "round 4: STAGE ESTALE for an expired or absent accepted feed is not-offered, "
           "certificate date check (validity DER walk, UTCTime/GeneralizedTime, truncations; clock vs certificate; hourly retry; "
           "no balloon), stored feed channel/expiry/clock\n");
}

/* ---- round 5: what ciuki-update repair prints before it writes ---- */
static void test_round5(void)
{
    char out[96];
    unsigned saved_sequence = K.sequence;
    /* a sound record: its floor, nothing to repair, a given sequence not mentioned */
    K.sequence = 57; K.record_damaged = K.floor_unknown = false;
    CHECK(ota_repair_preview(&IO, "beta", 570000, out, sizeof(out)) && !strcmp(out, "floor=57\nrecord=sound\n"));
    /* damaged with a known floor (the boot memory or FEED.TXT): the given sequence is not used */
    K.record_damaged = true;
    CHECK(ota_repair_preview(&IO, "beta", 570000, out, sizeof(out)) && !strcmp(out, "floor=57\nrecord=damaged\ngiven=570000 used=no\n"));
    CHECK(ota_repair_preview(&IO, "beta", 0, out, sizeof(out)) && !strcmp(out, "floor=57\nrecord=damaged\n"));
    /* damaged and unknown: the given sequence will be used, so nothing is said against it */
    K.floor_unknown = true; K.sequence = 0;
    CHECK(ota_repair_preview(&IO, "beta", 57, out, sizeof(out)) && !strcmp(out, "floor=unknown\nrecord=damaged\n"));
    /* INFO for every session, Guests included; a buffer too small is refused, never cut */
    K.guest = true;
    CHECK(ota_repair_preview(&IO, "beta", 57, out, sizeof(out)));
    K.guest = false;
    CHECK(!ota_repair_preview(&IO, "beta", 57, out, 10) && !out[0]);
    CHECK(!ota_repair_preview(&IO, "beta", 57, NULL, 0));
    K.sequence = saved_sequence; K.record_damaged = K.floor_unknown = false;
    printf("PASS ota round 5: repair preview (floor known or unknown, record damaged or sound, an administrator's sequence "
           "not used above a known floor)\n");
}

/* ---- round 6: busy files, the exact floor, the number typed twice ---- */
static void test_round6(void)
{
    char reason[96], out[128];
    uint64_t needed = 0;
    struct ota_local base = computer(ID_A, DOS_BASE);
    struct ota_check *c = calloc(1, sizeof(*c)); struct ciuki_update_cache st;
    /* Finding 4: INFO answers EBUSY while an update operation holds the flag.
     * Install reports OTA_BUSY (round 5: "interrupted", a missing download),
     * and download stops before BEGIN with the kernel's words. */
    reset_world(); CHECK(ota_check(&IO, &cfg, &base, c) == OTA_FOUND);
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_OK && K.complete);
    K.info_busy = true;
    CHECK(ota_install(&IO, &cfg, &c->record, &st, &needed) == OTA_BUSY && st.error == -EBUSY && K.stages == 0);
    CHECK(strstr(log_text, "result=busy") != NULL);
    clear(); unsigned begins = K.begins;
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_BUSY && K.begins == begins && strstr(reason, "try again later"));
    K.info_busy = false;
    /* A sharing conflict (another program holds FEEDSEQ.TXT, FEED.TXT or the
     * download) is EBUSY from the kernel: OTA_BUSY, never OTA_DENIED, and the
     * agent's "this account cannot download" stop does not happen. */
    K.share_busy = true;
    CHECK(ota_check(&IO, &cfg, &base, c) == OTA_BUSY && strstr(c->reason, "try again later"));
    CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_BUSY);
    CHECK(ota_install(&IO, &cfg, &c->record, &st, &needed) == OTA_BUSY);
    K.share_busy = false;
    /* Finding 2: the reset preview (floor, record, the change) and the floor INFO reports */
    K.sequence = 57; K.record_damaged = K.floor_unknown = false;
    struct ota_floor_info f;
    CHECK(!ota_floor(&IO, "beta", &f) && f.floor == 57 && !f.unknown && !f.damaged);
    CHECK(ota_reset_preview(&IO, "beta", 12, out, sizeof(out)) && !strcmp(out, "floor=57\nrecord=sound\nreset=12\nchange=lower\n"));
    CHECK(ota_reset_preview(&IO, "beta", 57, out, sizeof(out)) && !strcmp(out, "floor=57\nrecord=sound\nreset=57\nchange=same\n"));
    CHECK(ota_reset_preview(&IO, "beta", 90, out, sizeof(out)) && !strcmp(out, "floor=57\nrecord=sound\nreset=90\nchange=higher\n"));
    K.floor_unknown = K.record_damaged = true; K.sequence = 0;
    CHECK(!ota_floor(&IO, "beta", &f) && f.unknown && f.damaged && f.floor == 0);
    CHECK(ota_reset_preview(&IO, "beta", 12, out, sizeof(out)) && !strcmp(out, "floor=unknown\nrecord=damaged\nreset=12\nchange=unknown\n"));
    CHECK(!ota_reset_preview(&IO, "beta", 0, out, sizeof(out)));
    CHECK(!ota_reset_preview(&IO, "beta", 12, out, 20) && !out[0]);
    K.info_busy = true;
    CHECK(ota_floor(&IO, "beta", &f) == -EBUSY && strstr(f.reason, "try again later"));
    CHECK(!ota_reset_preview(&IO, "beta", 12, out, sizeof(out)));
    K.info_busy = false;
    /* RESET reaches the kernel with the exact number; a standard user is refused */
    memset(&st, 0, sizeof(st)); st.action = CIUKI_UPDATE_CACHE_RESET; st.sequence = 12; snprintf(st.channel, sizeof(st.channel), "beta");
    CHECK(!IO.cache(IO.ctx, &st, 0) && K.sequence == 12 && K.resets == 1 && !(st.flags & CIUKI_UPDATE_CACHE_FLOOR_UNKNOWN));
    K.standard = true; st.action = CIUKI_UPDATE_CACHE_RESET; st.sequence = 9;
    CHECK(IO.cache(IO.ctx, &st, 0) == -EPERM && K.sequence == 12 && K.resets == 1);
    K.standard = false;
    /* the number typed twice: the same decimal number, a typed line's CR/LF ignored */
    uint32_t v = 0;
    CHECK(ota_sequence_text("57", 2, &v) && v == 57);
    CHECK(ota_sequence_text("4294967295", 10, &v) && v == 4294967295u);
    CHECK(!ota_sequence_text("4294967296", 10, &v) && !ota_sequence_text("0", 1, &v) && !ota_sequence_text("057", 3, &v));
    CHECK(!ota_sequence_text("", 0, &v) && !ota_sequence_text("5a", 2, &v) && !ota_sequence_text("-5", 2, &v) && !ota_sequence_text("+5", 2, &v));
    CHECK(ota_confirm_number("57\n", 57) && ota_confirm_number("57\r\n", 57) && ota_confirm_number("57", 57));
    CHECK(!ota_confirm_number("58\n", 57) && !ota_confirm_number("", 57) && !ota_confirm_number(NULL, 57) && !ota_confirm_number("0", 0));
    CHECK(!ota_confirm_number(" 57", 57) && !ota_confirm_number("5 7", 57) && !ota_confirm_number("570", 57));
    K.sequence = 0; K.record_damaged = K.floor_unknown = false;
    free(c);
    printf("PASS ota round 6: INFO EBUSY is busy for install and download (no BEGIN), sharing conflicts busy not denied, "
           "reset preview (lower/same/higher/unknown), RESET exact floor, the number typed twice\n");
}

/* Round 7 (review r6 finding 9): `ciuki-update repair sequence=<n>` asks for
 * the number twice when the floor is unknown and also when INFO fails (round
 * 6 skipped the question when INFO answered EBUSY or EIO). */
static void test_round7(void)
{
    K.sequence = 57; K.record_damaged = K.floor_unknown = false; K.info_busy = false;
    CHECK(!ota_repair_confirm_needed(&IO, "beta", 57) && !ota_repair_confirm_needed(&IO, "beta", 0));
    K.floor_unknown = K.record_damaged = true; K.sequence = 0;
    CHECK(ota_repair_confirm_needed(&IO, "beta", 57) && !ota_repair_confirm_needed(&IO, "beta", 0));
    K.info_busy = true;
    CHECK(ota_repair_confirm_needed(&IO, "beta", 57) && !ota_repair_confirm_needed(&IO, "beta", 0));
    K.floor_unknown = K.record_damaged = false; K.sequence = 57;
    CHECK(ota_repair_confirm_needed(&IO, "beta", 57));        /* INFO failed: the floor cannot be known here */
    K.info_busy = false; K.share_busy = true;
    CHECK(ota_repair_confirm_needed(&IO, "beta", 57));
    K.share_busy = false; K.sequence = 0; K.record_damaged = K.floor_unknown = false;
    printf("PASS ota round 7: repair sequence= typed twice when the floor is unknown or INFO fails (EBUSY)\n");
}

/* ---- release mode ---- */
static uint8_t *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long k = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t)k + 1); if (fread(d, 1, (size_t)k, f) != (size_t)k) { free(d); d = 0; }
    fclose(f); if (n) *n = (size_t)k; return d;
}
static int release_mode(const char *site, const char *point)
{
    reset_world();
    S.nroutes = 0; S.utc = (int64_t)time(NULL);          /* the tool signs a feed valid from now */
    K.release = true; CHECK(!update_unhex(point, K.point, 65) && K.point[0] == 4);
    char path[600]; size_t fn = 0, sn = 0;
    snprintf(path, sizeof(path), "%s/feed.txt", site); uint8_t *ft = slurp(path, &fn);
    snprintf(path, sizeof(path), "%s/feed.sig", site); uint8_t *fs = slurp(path, &sn);
    CHECK(ft && fs);
    if (!ft || !fs) return 1;
    serve("/updates/beta/feed.txt", ft, fn); serve("/updates/beta/feed.sig", fs, sn);
    struct update_feed_header h; CHECK(update_feed_parse((const char *)ft, fn, &h, 0, 0, 0));
    static uint8_t *files[64];
    CHECK(h.records <= 64);
    if (h.records > 64) return 1;
    for (uint32_t i = 1; i <= h.records; i++) {              /* records count from 1 */
        struct update_feed_record r; CHECK(update_feed_parse((const char *)ft, fn, &h, i, &r, 0));
        snprintf(path, sizeof(path), "%s/%s", site, r.url); size_t n = 0; files[i - 1] = slurp(path, &n);
        CHECK(files[i - 1] && n == r.size);
        char web[300]; snprintf(web, sizeof(web), "/updates/beta/%s", r.url); serve(web, files[i - 1], n);
    }
    struct ota_check *c = calloc(1, sizeof(*c)); struct ciuki_update_cache st; char reason[96];
    unsigned found = 0;
    for (uint32_t i = 1; i <= h.records; i++) {
        struct update_feed_record r; CHECK(update_feed_parse((const char *)ft, fn, &h, i, &r, 0));
        struct ota_local l = computer(r.from_identity, r.has_dos ? r.dos_sha256 : "");
        clear();
        CHECK(ota_check(&IO, &cfg, &l, c) == OTA_FOUND && c->record.index == i);
        CHECK(ota_download(&IO, &cfg, &c->record, &st, reason) == OTA_OK && K.complete);
        found += K.complete;
        struct ota_local done = computer(r.to_identity, "");
        CHECK(ota_check(&IO, &cfg, &done, c) == OTA_UP_TO_DATE);
    }
    struct ota_local other = computer("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", "");
    if (h.records) CHECK(ota_check(&IO, &cfg, &other, c) == OTA_OTHER_VERSION && c->needs[0]);
    else CHECK(ota_check(&IO, &cfg, &other, c) == OTA_UP_TO_DATE);   /* feed-init: header only, "up to date" */
    /* a package's manifest signature presented as the feed signature */
    if (h.records && files[0]) {
        const uint8_t *p = files[0];
        uint32_t m = (uint32_t)p[4] | (uint32_t)p[5] << 8 | (uint32_t)p[6] << 16 | (uint32_t)p[7] << 24;
        uint32_t sl = (uint32_t)p[8] | (uint32_t)p[9] << 8 | (uint32_t)p[10] << 16 | (uint32_t)p[11] << 24;
        serve("/updates/beta/feed.sig", p + 16 + m, sl);
        CHECK(ota_check(&IO, &cfg, &other, c) == OTA_BAD_SIGNATURE);
        /* and the feed signature does not verify the package manifest */
        CHECK(update_verify_signature_key(p + 16, m, fs, sn, K.point, 65) != 0);
    }
    printf("release: records=%u downloaded=%u sequence=%u\n", h.records, found, h.sequence);
    free(c); free(ft); free(fs);
    for (uint32_t i = 0; i < h.records; i++) free(files[i]);   /* files[] is 0-based */
    return 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    for (unsigned i = 0; i < sizeof(pkg_base); i++) pkg_base[i] = (uint8_t)(i * 7 + 1);
    for (unsigned i = 0; i < sizeof(pkg_games); i++) pkg_games[i] = (uint8_t)(i * 11 + 3);
    for (unsigned i = 0; i < sizeof(pkg_b); i++) pkg_b[i] = (uint8_t)(i * 5 + 9);
    feed_n = make_feed(feed, sizeof(feed), 5, "beta", "2027-03-25T10:00:00Z"); sign_feed(feed, feed_n, sig);
    feed_old_n = make_feed(feed_old, sizeof(feed_old), 4, "beta", "2027-03-25T10:00:00Z"); sign_feed(feed_old, feed_old_n, sig_old);
    memcpy(sig_bad, sig, 4); sig_bad[0] ^= 1;
    if (argc == 3 && !strcmp(argv[1], "--x509")) {         /* round 3: a certificate's validity as the client reads it */
        size_t n = 0; uint8_t *d = slurp(argv[2], &n); int64_t a = 0, b = 0;
        bool ok = d && ota_x509_validity(d, n, &a, &b);
        free(d);
        if (ok) printf("validity %lld %lld\n", (long long)a, (long long)b);
        return ok ? 0 : 1;
    }
    if (argc == 4 && !strcmp(argv[1], "--release")) {
        int r = release_mode(argv[2], argv[3]);
        printf("ota_test: %u checks, %u failures\n", checks, failures);
        return r || failures;
    }
    test_urls(); test_check(); test_download(); test_agent(); test_round2(); test_round3(); test_round5(); test_round6(); test_round7();
    clear(); free(S.resp);
    printf("ota_test: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
