/* SPDX-License-Identifier: MIT
 * fx-updatedist: the CiukiOS side of the update client (ota_native.h). The
 * transport is the log uploader's (apps/hwreport/upload_native.c): the
 * resolver, a nonblocking TCP socket and, for https, the browser's TLS port
 * with server verification against the machine trust store (round 3, the
 * Windows XP model: Automatic Updates runs as LocalSystem and trusts the Local
 * Computer store, never a user's personal roots: the pinned anchors plus the
 * roots an administrator installed in /System/Settings/Trusted Roots,
 * ciuki_tls_create_system); plain http only when the
 * administrator configured an http:// feed (a LAN mirror: the feed signature
 * and the package signature carry the trust, not the channel).
 * Round 2: the clock is the TLS layer's (ciuki_tls_clock: a qualified RTC
 * time after 2026-01-01), so the feed's expiry and the certificates are
 * checked against the same date; a clock refusal (CIUKI_TLS_CLOCK) or a
 * certificate outside its validity at that date (BR_ERR_X509_EXPIRED,
 * CIUKI_TLS_DATE; ota_tls.h) is OTA_CLOCK, which CiukiOS Update words as "check the
 * date and time". Round 3 (finding 5): a certificate outside its validity is
 * OTA_CLOCK only when this client's own check finds the date wrong (before
 * 2026-01-01, before the last accepted feed's issue time, or before the
 * server certificate's notBefore; ota_tls_date), otherwise OTA_CERTIFICATE,
 * a server fault retried at the normal interval. Drive C:'s free space is /dev/media MEDIA_GET_SPACE of
 * drive 2 (as Files and the log collector read it); a count still running
 * in the background is not trusted (the kernel's ENOSPC decides). */
#include "ota_native.h"
#include "ota_tls.h"
#include <ciuki/media.h>
#include <ciuki/net.h>
#include <ciuki/recovery.h>
#include <ciuki/security.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#include "../../sdk/private/machine_folders.h" /* fx-folderids: ciuki_settings_path */

struct ota_native {
    struct ota_io io;
    int fd;
    struct ciuki_tls *tls;
    volatile int *cancel;
    void (*progress)(void *, uint32_t, uint32_t);
    void *progress_ctx;
};

static uint64_t now_ms(void *ctx)
{
    (void)ctx; struct timespec t = {0}; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
static int64_t utc(void *ctx)
{
    (void)ctx; struct timespec t = {0}; uint32_t days = 0, seconds = 0;
    if (!ciuki_tls_clock(&days, &seconds)) return -1;     /* not a qualified real-time clock */
    return clock_gettime(CLOCK_REALTIME, &t) ? -1 : (int64_t)t.tv_sec;
}
static int disk_free(void *ctx, uint64_t *bytes)
{
    (void)ctx;
    struct ciuki_media_space sp = {.version = CIUKI_MEDIA_VERSION, .size = sizeof(sp), .drive = 2};
    int fd = open("/dev/media", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    int e = ciuki_devctl(fd, MEDIA_GET_SPACE, &sp, sizeof(sp)) ? -errno : 0;
    close(fd);
    if (!e && (!sp.cluster_bytes || (sp.flags & CIUKI_MEDIA_SPACE_COUNTING))) e = -EAGAIN;
    if (!e) *bytes = (uint64_t)(sp.free_clusters > sp.total_clusters ? sp.total_clusters : sp.free_clusters) * sp.cluster_bytes;
    return e;
}
static int route_to(uint32_t address, int resolved)
{
    struct ciuki_net_routes r = {0};
    if (ciuki_net_info(CIUKI_NET_INFO_ROUTES, &r, sizeof(r)) || r.version != 1 || r.size != sizeof(r) || r.count > CIUKI_NET_ROUTES_MAX) return 0;
    for (unsigned i = 0; i < r.count; i++) {
        const struct ciuki_net_route *p = &r.routes[i];
        if (p->interface_address && (ntohl(p->interface_address) >> 24) != 127 &&
            (!resolved || (address & p->mask) == p->destination)) return 1;
    }
    return 0;
}
static bool online(void *ctx) { (void)ctx; return route_to(0, 0) != 0; }
static bool cancelled(void *ctx) { struct ota_native *n = ctx; return n->cancel && *n->cancel; }
static void disconnect(void *ctx)
{
    struct ota_native *n = ctx;
    ciuki_tls_free(n->tls); n->tls = NULL;
    if (n->fd >= 0) close(n->fd);
    n->fd = -1;
}
static int wait_check(struct ota_native *n, uint64_t end)
{
    if (cancelled(n)) return -OTA_CANCELLED;
    return now_ms(n) >= end ? -OTA_TIMEOUT : 0;
}
static int wait_socket(struct ota_native *n, short events, uint64_t end)
{
    uint64_t before = now_ms(n);
    int e = wait_check(n, end); if (e) return e;
    struct pollfd p = {n->fd, events, 0};
    int k = poll(&p, 1, 50);
    if (k < 0 && errno != EINTR) return -OTA_CONNECTION;
    if (k > 0 && (p.revents & (POLLERR | POLLNVAL))) return -OTA_CONNECTION;
    if (k > 0 && (p.revents & POLLHUP) && !(events == POLLIN && (p.revents & POLLIN))) return -OTA_CONNECTION;
    if (k != 0 || now_ms(n) == before) {
        struct timespec delay = {.tv_nsec = 10000000};
        if (nanosleep(&delay, NULL) && errno != EINTR) return -OTA_CONNECTION;
    }
    e = wait_check(n, end);
    return e ? e : k > 0 && (p.revents & events) ? 1 : 0;
}
/* The issue time of the last feed the kernel accepted (FEED.TXT): a moment
 * this computer's clock is known to have passed; -1 when there is none. */
static int64_t known_moment(void)
{
    char *text = malloc(UPDATE_FEED_MAX + 1); size_t bytes = 0; int64_t t = -1;
    if (text && !ota_native_last_feed(text, UPDATE_FEED_MAX + 1, &bytes, NULL)) t = ota_feed_issued(text, bytes);
    free(text);
    return t;
}
/* A TLS failure as an OTA status; a certificate date failure goes through
 * the client's own check of the date (round 3, ota_tls.h ota_tls_date). */
static int tls_fail(struct ota_native *n, enum ciuki_tls_error err, int engine)
{
    int s = ota_tls_failure(err, engine);
    if (s != -OTA_CERTIFICATE || !ota_tls_date_failure(err, engine)) return s;
    const unsigned char *der = NULL; const struct ciuki_tls_cert *certs = NULL;
    unsigned count = n->tls ? ciuki_tls_certificates(n->tls, &der, &certs) : 0;
    s = ota_tls_date(utc(n), known_moment(), count ? der + certs[0].offset : NULL, count ? certs[0].bytes : 0);
    ota_native_log(s == -OTA_CLOCK ? "[update] tls certificate-date verdict=clock" : "[update] tls certificate-date verdict=certificate");
    return s;
}
static int tls_turn(struct ota_native *n, uint64_t end)
{
    int e = wait_check(n, end); if (e) return e;
    size_t budget = 16384;
    enum ciuki_tls_error err = ciuki_tls_pump(n->tls, n->fd, &budget, NULL);
    if (err) return err == CIUKI_TLS_IO || err == CIUKI_TLS_EOF ? -OTA_CONNECTION : tls_fail(n, err, ciuki_tls_engine_error(n->tls));
    unsigned state = ciuki_tls_state(n->tls);
    if (state & BR_SSL_CLOSED) {
        int engine = ciuki_tls_engine_error(n->tls);
        return engine ? tls_fail(n, CIUKI_TLS_PROTOCOL, engine) : -OTA_CONNECTION;
    }
    if (budget == 16384) {
        e = wait_socket(n, (short)((state & BR_SSL_SENDREC) ? POLLOUT : POLLIN), end);
        return e < 0 ? e : 0;
    }
    return 0;
}
static int open_url(void *ctx, const struct update_url *u, uint64_t end)
{
    struct ota_native *n = ctx; struct ciuki_resolve_query q = {0}; int e = 0;
    uint64_t dns_end = now_ms(n) + 10000u; if (dns_end > end) dns_end = end;
    if (ciuki_resolve4_begin(u->host, &q)) return -OTA_CONNECTION;
    while (q.status == 4) {
        e = wait_check(n, dns_end); if (e) break;
        struct timespec delay = {.tv_nsec = 10000000};
        if (nanosleep(&delay, NULL) && errno != EINTR) { e = -OTA_CONNECTION; break; }
        q.action = CIUKI_RESOLVE_POLL;
        if (ciuki_resolve4_query(&q)) { e = -OTA_CONNECTION; break; }
    }
    if (e) { q.action = CIUKI_RESOLVE_CANCEL; (void)ciuki_resolve4_query(&q); return e; }
    if (q.status) return -OTA_CONNECTION;
    if (!route_to(q.address, 1)) return -OTA_OFFLINE;
    n->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (n->fd < 0) return -OTA_CONNECTION;
    int flags = fcntl(n->fd, F_GETFL, 0);
    if (flags < 0 || fcntl(n->fd, F_SETFL, flags | O_NONBLOCK) < 0) { disconnect(n); return -OTA_CONNECTION; }
    struct sockaddr_in peer = {.sin_family = AF_INET, .sin_port = htons(u->port), .sin_addr = {.s_addr = q.address}};
    if (connect(n->fd, (const struct sockaddr *)&peer, sizeof(peer))) {
        if (errno != EINPROGRESS) e = -OTA_CONNECTION;
        else for (;;) {
            int k = wait_socket(n, POLLOUT, end);
            if (k < 0) { e = k; break; }
            if (!k) continue;
            int error = 0; socklen_t len = sizeof(error);
            if (getsockopt(n->fd, SOL_SOCKET, SO_ERROR, &error, &len) || error) e = -OTA_CONNECTION;
            break;
        }
    }
    if (!e && u->https) {
        enum ciuki_tls_error error = CIUKI_TLS_OK;
        n->tls = ciuki_tls_create_system(u->host, &error);   /* round 3: the machine trust store only */
        if (!n->tls) e = tls_fail(n, error, 0);
        while (!e && !(ciuki_tls_state(n->tls) & BR_SSL_SENDAPP)) e = tls_turn(n, end);
    }
    if (e) disconnect(n);
    return e;
}
static long send_bytes(void *ctx, const void *buf, size_t len, uint64_t end)
{
    struct ota_native *n = ctx;
    if (!n->tls) {
        for (;;) {
            int e = wait_check(n, end); if (e) return e;
            ssize_t k = send(n->fd, buf, len, 0);
            if (k > 0) return (long)k;
            if (k < 0 && errno != EAGAIN && errno != EINTR) return -OTA_CONNECTION;
            e = wait_socket(n, POLLOUT, end); if (e < 0) return e;
        }
    }
    size_t room = 0; unsigned char *p;
    for (;;) {
        int e = wait_check(n, end); if (e) return e;
        p = ciuki_tls_write(n->tls, &room); if (p && room) break;
        e = tls_turn(n, end); if (e) return e;
    }
    if (len > room) len = room;
    memcpy(p, buf, len); ciuki_tls_write_ack(n->tls, len); ciuki_tls_flush(n->tls);
    while (ciuki_tls_state(n->tls) & BR_SSL_SENDREC) { int e = tls_turn(n, end); if (e) return e; }
    return (long)len;
}
static long recv_bytes(void *ctx, void *buf, size_t cap, uint64_t end)
{
    struct ota_native *n = ctx;
    if (!n->tls) {
        for (;;) {
            int e = wait_check(n, end); if (e) return e;
            ssize_t k = recv(n->fd, buf, cap, 0);
            if (k >= 0) return (long)k;
            if (errno != EAGAIN && errno != EINTR) return -OTA_CONNECTION;
            e = wait_socket(n, POLLIN, end); if (e < 0) return e;
        }
    }
    for (;;) {
        int e = wait_check(n, end); if (e) return e;
        size_t k = 0; const unsigned char *p = ciuki_tls_read(n->tls, &k);
        if (p && k) { if (k > cap) k = cap; memcpy(buf, p, k); ciuki_tls_read_ack(n->tls, k); return (long)k; }
        if (ciuki_tls_state(n->tls) & BR_SSL_CLOSED) {
            int engine = ciuki_tls_engine_error(n->tls);
            return engine ? tls_fail(n, CIUKI_TLS_PROTOCOL, engine) : 0;
        }
        e = tls_turn(n, end);
        if (e == -OTA_CONNECTION && (ciuki_tls_state(n->tls) & BR_SSL_CLOSED) && !ciuki_tls_engine_error(n->tls)) return 0;
        if (e) return e;
    }
}
static int cache(void *ctx, struct ciuki_update_cache *job, const void *data)
{
    (void)ctx;
    job->data = (uint32_t)(uintptr_t)data;
    return ciuki_update_cache(job) ? -errno : 0;
}
static void progress(void *ctx, uint32_t held, uint32_t total)
{ struct ota_native *n = ctx; if (n->progress) n->progress(n->progress_ctx, held, total); }
static void log_line(void *ctx, const char *line) { (void)ctx; ota_native_log(line); }

struct ota_native *ota_native_open(volatile int *cancel, void (*cb)(void *, uint32_t, uint32_t), void *cb_ctx)
{
    struct ota_native *n = calloc(1, sizeof(*n));
    if (!n) return NULL;
    n->fd = -1; n->cancel = cancel; n->progress = cb; n->progress_ctx = cb_ctx;
    n->io = (struct ota_io){ .ctx = n, .now_ms = now_ms, .utc = utc, .online = online, .open = open_url, .send = send_bytes,
                             .recv = recv_bytes, .close = disconnect, .cache = cache, .cancelled = cancelled,
                             .progress = progress, .log = log_line, .disk_free = disk_free };
    return n;
}
const struct ota_io *ota_native_io(struct ota_native *n) { return &n->io; }
void ota_native_close(struct ota_native *n) { if (n) { disconnect(n); free(n); } }

/* ---- settings ---- */
static int read_small(const char *path, char *out, size_t cap, size_t *bytes)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    size_t used = 0;
    for (;;) {
        ssize_t k = read(fd, out + used, cap - 1 - used);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        used += (size_t)k;
        if (used == cap - 1) break;
    }
    close(fd);
    out[used] = 0; if (bytes) *bytes = used;
    return 0;
}
void ota_native_config(struct update_config *out)
{
    char spelled[96], text[UPDATE_CONFIG_MAX + 2]; size_t n = 0;
    const char *path = ciuki_settings_path("/System/Settings/" UPDATE_CONFIG_LEAF, spelled, sizeof(spelled));
    if (read_small(path, text, sizeof(text), &n) || n > UPDATE_CONFIG_MAX || !update_config_parse(text, n, out))
        update_config_defaults(out);
}
int ota_config_text(const struct update_config *c, char *out, size_t cap)
{
    static const char *const modes[] = {"download", "notify", "off"};
    int n = snprintf(out, cap, "# CiukiOS Update: Automatic Updates (download|notify|off), feed location, channel\n"
                               "automatic=%s\nfeed=%s\nchannel=%s\n", modes[c->automatic <= UPDATE_AUTO_OFF ? c->automatic : 0], c->feed, c->channel);
    if (n < 0 || (size_t)n >= cap) return -ENAMETOOLONG;
    struct update_config check;
    return update_config_parse(out, (size_t)n, &check) ? n : -EINVAL;
}
int ota_native_save_config(const struct update_config *c)
{
    char text[UPDATE_CONFIG_MAX + 1];
    int n = ota_config_text(c, text, sizeof(text));
    if (n < 0) return n;
    return ciuki_system_setting_set(CIUKI_SYSTEM_SETTING_UPDATES, text, (size_t)n) ? -errno : 0;
}

/* ---- this computer ---- */
/* config/version.json's SemVer (uname version) as the release label: "1.0.0-beta.1" -> "1.0.0 Beta 1". */
static void display_version(const char *semver, char *out, size_t cap)
{
    const char *dash = strchr(semver, '-');
    if (!dash) { snprintf(out, cap, "%s", semver); return; }
    const char *stage = dash + 1, *dot = strchr(stage, '.');
    const char *word = !strncmp(stage, "alpha", 5) ? "Alpha" : !strncmp(stage, "beta", 4) ? "Beta" : !strncmp(stage, "rc", 2) ? "Release Candidate" : NULL; /* l10n-ignore: the release label, compared with the feed's from_version */
    if (!word || !dot) { snprintf(out, cap, "%s", semver); return; }
    snprintf(out, cap, "%.*s %s %s", (int)(dash - semver), semver, word, dot + 1);
}
int ota_native_local(struct ota_local *out)
{
    memset(out, 0, sizeof(*out));
    struct ciuki_update_job job; memset(&job, 0, sizeof(job));
    job.action = CIUKI_UPDATE_STATUS;
    if (ciuki_update(&job)) return -errno;
    if (!update_feed_hex64(job.identity, strlen(job.identity))) return -ENOENT;   /* "none": no SFC.LST */
    snprintf(out->identity, sizeof(out->identity), "%s", job.identity);
    char sha[80]; size_t n = 0;
    if (!read_small("/System/DOS/UNIFIED.SHA", sha, sizeof(sha), &n))
        (void)update_feed_dos_sha(sha, n, out->dos_sha256);   /* folded, then checked: the kernel's own reading (round 3) */
    struct utsname u;
    if (!uname(&u)) display_version(u.version, out->version, sizeof(out->version));
    return 0;
}
int ota_native_last_feed(char *text, size_t cap, size_t *bytes, int64_t *checked_utc)
{
    /* Round 7 (review r6 finding 3): C:\SYSTEM\UPDATE is SYSTEM-only, so
     * no program of this session holds FEED.TXT open against the kernel's
     * writes: the kernel reads it (op UPDATE_CACHE READ; FEEDTXT.NEW after a
     * cut between FEED's two renames, round 6) and gives its write time. */
    char probe;
    size_t got = 0, want = text && cap > 1 ? cap - 1 : 0;
    if (want > CIUKI_UPDATE_CACHE_FEED_MAX) want = CIUKI_UPDATE_CACHE_FEED_MAX;
    uint32_t written = 0;
    if (bytes) *bytes = 0;
    if (ciuki_update_read("FEED.TXT", want ? text : &probe, want ? want : 1, &got, NULL, &written)) return -errno;
    if (checked_utc) *checked_utc = written ? (int64_t)written : -1;
    if (want) { text[got] = 0; if (bytes) *bytes = got; }
    return 0;
}
bool ota_native_admin(void)
{
    struct ciuki_credential c; memset(&c, 0, sizeof(c));
    if (ciuki_security_self(&c)) return false;
    for (unsigned i = 0; i < c.group_count && i < 8; i++) if (c.groups[i] == CIUKI_GID_ADMINISTRATORS) return true;
    return c.uid == CIUKI_UID_SYSTEM && !c.session_id;
}
int ota_native_status(struct ciuki_update_job *job)
{
    memset(job, 0, sizeof(*job));
    job->action = CIUKI_UPDATE_STATUS;
    return ciuki_update(job) ? -errno : 0;
}
/* A client record: standard error (inherited from the desktop or the SSH
 * session) and the session's own UPDATE.LOG, which Collect logs gathers
 * (ulog:). The kernel's [update] records (feed, cache) reach the boot log and
 * netlog by themselves. No record carries a URL or a user's file name. */
void ota_native_log(const char *line)
{
    if (!line) return;
    fprintf(stderr, "%s\n", line);
    char when[21], text[256];
    time_t now = time(NULL);
    ota_utc_text(now > 0 ? (int64_t)now : 0, when);
    int n = snprintf(text, sizeof(text), "%s %s\n", when, line);
    if (n <= 0) return;
    if ((size_t)n >= sizeof(text)) { n = (int)sizeof(text) - 1; text[n - 1] = '\n'; }
    (void)ciuki_system_log_write(CIUKI_SYSTEM_LOG_USER, "UPDATE.LOG", 0, text, (size_t)n, 0);
}
