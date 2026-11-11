/* SPDX-License-Identifier: MIT
 * POP3 (RFC 1939), SMTP (RFC 5321, AUTH RFC 4954 with LOGIN and PLAIN
 * RFC 4616) and NNTP (RFC 3977, XOVER RFC 2980, AUTHINFO RFC 4643)
 * sessions of Mail and News (NW-9). */
#include "session.h"
#include "mime.h"
#include <errno.h>
#ifdef __CIUKIOS__
#include <ciuki/abi.h>   /* EPROTO and the other network errno values of the ABI */
#endif
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

struct conn { struct mail_net *net; int fd; size_t at, used; char in[4096], line[1024]; };
struct buf { char *data; size_t used, cap; };
static void erase(void *p, size_t n) { volatile unsigned char *v = p; while (n--) *v++ = 0; }
static uint64_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000; }
static int cancelled(struct conn *c) { return c->net->cancel && *c->net->cancel; }
static uint64_t deadline(struct conn *c) { return now_ms() + (c->net->timeout_ms ? c->net->timeout_ms : 30000); }
static int wait_fd(struct conn *c, short events, uint64_t end)
{
    for (;;) {
        if (cancelled(c)) return -ECANCELED;
        uint64_t t = now_ms(); if (t >= end) return -ETIMEDOUT;
        struct pollfd p = {c->fd, events, 0}; int n = poll(&p, 1, (int)(end - t > 100 ? 100 : end - t));
        if (n < 0) { if (errno == EINTR) continue; return -errno; }
        if (n && (p.revents & (events | POLLHUP))) return 0;
        if (n && (p.revents & (POLLERR | POLLNVAL))) return -ECONNRESET;
    }
}
static int conn_send(struct conn *c, const char *p, size_t n)
{
    uint64_t end = deadline(c);
    while (n) {
        int e = wait_fd(c, POLLOUT, end); if (e) return e;
        ssize_t w = send(c->fd, p, n, MSG_NOSIGNAL);
        if (w < 0) { if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue; return -errno; }
        if (!w) return -EPIPE;
        p += w; n -= (size_t)w;
    }
    return 0;
}
/* One CRLF line (bare LF tolerated) into c->line, without the line end. */
static int conn_line(struct conn *c)
{
    uint64_t end = deadline(c); size_t n = 0;
    for (;;) {
        if (c->at == c->used) {
            int e = wait_fd(c, POLLIN, end); if (e) return e;
            ssize_t r = recv(c->fd, c->in, sizeof(c->in), 0);
            if (r < 0) { if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue; return -errno; }
            if (!r) return -ECONNRESET;
            c->at = 0; c->used = (size_t)r;
        }
        char ch = c->in[c->at++];
        if (ch == '\n') { if (n && c->line[n - 1] == '\r') n--; c->line[n] = 0; return 0; }
        if (!ch) return -EPROTO;
        if (n + 1 >= sizeof(c->line)) return -EMSGSIZE;
        c->line[n++] = ch;
    }
}
static int sendf(struct conn *c, const char *fmt, ...)
{
    char line[600]; va_list ap; va_start(ap, fmt); int n = vsnprintf(line, sizeof(line), fmt, ap); va_end(ap);
    if (n < 0 || (size_t)n + 2 >= sizeof(line)) { erase(line, sizeof(line)); return -E2BIG; }
    if (memchr(line, '\r', (size_t)n) || memchr(line, '\n', (size_t)n)) { erase(line, sizeof(line)); return -EINVAL; }
    memcpy(line + n, "\r\n", 2);
    int e = conn_send(c, line, (size_t)n + 2); erase(line, sizeof(line)); return e;
}
static void remember_error(struct conn *c) { snprintf(c->net->error, sizeof(c->net->error), "%s", c->line); }
static int put(struct buf *b, const char *s, size_t n)
{
    if (b->used + n + 1 > MIME_MESSAGE_MAX) return -EFBIG;
    if (b->used + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 8192; while (cap < b->used + n + 1) cap *= 2;
        char *d = realloc(b->data, cap); if (!d) return -ENOMEM; b->data = d; b->cap = cap;
    }
    memcpy(b->data + b->used, s, n); b->used += n; b->data[b->used] = 0; return 0;
}
/* A dot-terminated multi-line block, dot-unstuffed, lines ending CRLF. */
static int read_block(struct conn *c, struct buf *b)
{
    for (;;) {
        int e = conn_line(c); if (e) return e;
        const char *l = c->line;
        if (l[0] == '.') { if (!l[1]) return 0; l++; }
        if ((e = put(b, l, strlen(l))) || (e = put(b, "\r\n", 2))) return e;
    }
}
/* Sends a message as a dot-stuffed block with CRLF line ends, then ".". */
static int send_block(struct conn *c, const char *m, size_t n)
{
    char *out = malloc(16384); if (!out) return -ENOMEM;
    size_t o = 0, column = 0; int e = 0;
    for (size_t i = 0; i < n && !e; i++) {
        if (m[i] == '\r' && i + 1 < n && m[i + 1] == '\n') continue;
        if (o + 4 >= 16384) { e = conn_send(c, out, o); o = 0; if (e) break; }
        if (m[i] == '\n' || m[i] == '\r') { out[o++] = '\r'; out[o++] = '\n'; column = 0; continue; }
        if (!m[i]) { e = -EPROTO; break; }
        if (!column && m[i] == '.') out[o++] = '.';
        if (++column > 998) { e = -EMSGSIZE; break; }
        out[o++] = m[i];
    }
    if (!e && n && m[n - 1] != '\n') { out[o++] = '\r'; out[o++] = '\n'; }
    if (!e) { memcpy(out + o, ".\r\n", 3); o += 3; e = conn_send(c, out, o); }
    free(out); return e;
}
static int conn_open(struct conn *c, struct mail_net *net, const char *host, unsigned port)
{
    memset(c, 0, sizeof(*c)); c->net = net; c->fd = -1; net->error[0] = 0;
    if (net->cancel && *net->cancel) return -ECANCELED;
    int e = net->connect(net->ctx, host, port, &c->fd); if (e) return e;
    int flags = fcntl(c->fd, F_GETFL, 0);
    if (flags < 0 || fcntl(c->fd, F_SETFL, flags | O_NONBLOCK) < 0) { e = -errno; close(c->fd); c->fd = -1; }
    return e;
}
static void conn_close(struct conn *c) { if (c->fd >= 0) close(c->fd); c->fd = -1; erase(c->line, sizeof(c->line)); erase(c->in, sizeof(c->in)); }
static void progress(struct mail_net *n, unsigned done, unsigned total) { if (n->progress) n->progress(n->progress_ctx, done, total); }

/* ---- POP3 ---- */
static int pop_ok(struct conn *c) { int e = conn_line(c); if (e) return e; if (!strncmp(c->line, "+OK", 3)) return 0; remember_error(c); return !strncmp(c->line, "-ERR", 4) ? -EACCES : -EPROTO; }
static int pop_cmd(struct conn *c, const char *fmt, const char *arg) { int e = sendf(c, fmt, arg); return e ? e : pop_ok(c); }
struct pop_entry { unsigned number; char uidl[72]; };
int pop3_receive(struct mail_net *net, const struct mail_store *s, const struct mail_account *a, const char *password, struct mail_result *r)
{
    struct conn *c = malloc(sizeof(*c)); if (!c) return -ENOMEM;
    int e = conn_open(c, net, a->server, a->port);
    struct pop_entry *list = NULL; unsigned count = 0; struct buf b = {0};
    if (!e) e = pop_ok(c);
    if (!e) e = pop_cmd(c, "USER %s", a->user);   /* l10n-ignore: protocol or interchange text */
    if (!e) { e = pop_cmd(c, "PASS %s", password ? password : ""); if (e == -EACCES) e = -EPERM; }   /* l10n-ignore: protocol or interchange text */
    int uidl = 1;
    if (!e) { e = sendf(c, "UIDL"); if (!e) { e = pop_ok(c); if (e == -EACCES) { uidl = 0; e = sendf(c, "LIST"); if (!e) e = pop_ok(c); } } }
    if (!e) {
        size_t cap = 0;
        for (;;) {
            if ((e = conn_line(c))) break;
            if (!strcmp(c->line, ".")) break;
            if (count == cap) { cap = cap ? cap * 2 : 64; if (cap > 65536) { e = -EFBIG; break; } struct pop_entry *n = realloc(list, cap * sizeof(*n)); if (!n) { e = -ENOMEM; break; } list = n; }
            struct pop_entry *p = &list[count]; char id[80] = ""; unsigned number;
            if (sscanf(c->line, "%u %79s", &number, id) < 1 || !number) { e = -EPROTO; break; }
            p->number = number; snprintf(p->uidl, sizeof(p->uidl), "%s", uidl ? id : ""); count++;
        }
    }
    for (unsigned i = 0; !e && i < count; i++) {
        progress(net, i, count);
        if (list[i].uidl[0] && store_uidl_seen(s, a->id, list[i].uidl)) { r->skipped++; continue; }
        char number[16]; snprintf(number, sizeof(number), "%u", list[i].number);
        b.used = 0;
        if ((e = pop_cmd(c, "RETR %s", number)) || (e = read_block(c, &b))) break;   /* l10n-ignore: protocol or interchange text */
        char file[24] = "";
        if ((e = store_add(s, mail_standard_folders[MAIL_INBOX], b.data ? b.data : "", b.used, 0, file))) break;
        if (list[i].uidl[0] && (e = store_uidl_add(s, a->id, list[i].uidl))) break;
        r->received++;
        /* Deletion only takes effect at QUIT (RFC 1939 UPDATE state), after the copy is safely stored. */
        if (!a->leave_on_server && (e = pop_cmd(c, "DELE %s", number))) break;   /* l10n-ignore: protocol or interchange text */
    }
    if (!e) { progress(net, count, count); e = pop_cmd(c, "QUIT", NULL); }
    if (b.data) erase(b.data, b.cap);
    free(b.data); free(list); conn_close(c); free(c); return e;
}

/* ---- SMTP ---- */
static int smtp_reply(struct conn *c, char *ehlo, size_t cap)
{
    unsigned code = 0;
    for (unsigned lines = 0; lines < 128; lines++) {
        int e = conn_line(c); if (e) return e;
        size_t n = strlen(c->line);
        if (n < 3 || c->line[0] < '2' || c->line[0] > '5' || c->line[1] < '0' || c->line[1] > '9' || c->line[2] < '0' || c->line[2] > '9' || (n > 3 && c->line[3] != ' ' && c->line[3] != '-')) return -EPROTO;
        unsigned v = (unsigned)atoi(c->line); if (code && v != code) return -EPROTO; code = v;
        if (ehlo && n > 4) { size_t used = strlen(ehlo); snprintf(ehlo + used, cap - used, "%s\n", c->line + 4); }
        if (n == 3 || c->line[3] == ' ') { if (code >= 400) remember_error(c); return (int)code; }
    }
    return -EPROTO;
}
static int smtp_expect(struct conn *c, int want) { int r = smtp_reply(c, NULL, 0); return r < 0 ? r : r == want ? 0 : r >= 500 ? -EACCES : r >= 400 ? -EAGAIN : -EPROTO; }
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static void b64(const unsigned char *s, size_t n, char *out)
{
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = (unsigned)s[i] << 16 | (i + 1 < n ? (unsigned)s[i + 1] << 8 : 0) | (i + 2 < n ? s[i + 2] : 0);
        out[o++] = B64[v >> 18]; out[o++] = B64[(v >> 12) & 63]; out[o++] = i + 1 < n ? B64[(v >> 6) & 63] : '='; out[o++] = i + 2 < n ? B64[v & 63] : '=';
    }
    out[o] = 0;
}
static int smtp_auth(struct conn *c, const char *capabilities, const char *user, const char *password)
{
    const char *auth = NULL;
    for (const char *p = capabilities; *p;) {
        if (!strncasecmp(p, "AUTH", 4) && (p[4] == ' ' || p[4] == '=')) { auth = p + 5; break; }
        const char *nl = strchr(p, '\n'); if (!nl) break; p = nl + 1;
    }
    if (!auth) { snprintf(c->net->error, sizeof(c->net->error), "AUTH"); return -EOPNOTSUPP; }
    const char *end = strchr(auth, '\n'); size_t span = end ? (size_t)(end - auth) : strlen(auth);
    char methods[256]; snprintf(methods, sizeof(methods), "%.*s", (int)(span < 255 ? span : 255), auth);
    int plain = 0, login = 0;
    for (char *t = strtok(methods, " "); t; t = strtok(NULL, " ")) { if (!strcasecmp(t, "PLAIN")) plain = 1; if (!strcasecmp(t, "LOGIN")) login = 1; }
    char *raw = calloc(1, 520), *enc = calloc(1, 704); int e = raw && enc ? 0 : -ENOMEM;
    size_t ul = strlen(user), pl = strlen(password);
    if (!e && (ul > 255 || pl > 255)) e = -E2BIG;
    if (!e && plain) {
        raw[0] = 0; memcpy(raw + 1, user, ul); raw[ul + 1] = 0; memcpy(raw + ul + 2, password, pl);
        b64((unsigned char *)raw, ul + pl + 2, enc);
        e = sendf(c, "AUTH PLAIN %s", enc); if (!e) e = smtp_expect(c, 235);   /* l10n-ignore: protocol or interchange text */
    } else if (!e && login) {
        e = sendf(c, "AUTH LOGIN"); if (!e) e = smtp_expect(c, 334);   /* l10n-ignore: protocol or interchange text */
        if (!e) { b64((const unsigned char *)user, ul, enc); e = sendf(c, "%s", enc); if (!e) e = smtp_expect(c, 334); }
        if (!e) { b64((const unsigned char *)password, pl, enc); e = sendf(c, "%s", enc); if (!e) e = smtp_expect(c, 235); }
    } else if (!e) e = -EOPNOTSUPP;
    if (raw) erase(raw, 520); if (enc) erase(enc, 704);
    free(raw); free(enc); return e == -EACCES ? -EPERM : e;
}
static int smtp_one(struct conn *c, const struct mail_account *a, char *m, size_t n, int *uncertain)
{
    char header[2048]; char (*rcpt)[160] = calloc(64, 160); if (!rcpt) return -ENOMEM;
    int count = 0;
    static const char *const fields[] = {"To", "Cc", "Bcc"};
    for (unsigned f = 0; f < 3; f++)
        if (!mime_header_raw(m, n, fields[f], header, sizeof(header)) && count < 64) { int k = mime_addresses(header, rcpt + count, (unsigned)(64 - count)); if (k > 0) count += k; }
    int e = count ? 0 : -EDESTADDRREQ;
    if (!e) e = sendf(c, "MAIL FROM:<%s>", a->email);   /* l10n-ignore: protocol or interchange text */
    if (!e) e = smtp_expect(c, 250);
    for (int i = 0; !e && i < count; i++) {
        if (strpbrk(rcpt[i], "<> \t")) { e = -EINVAL; break; }
        e = sendf(c, "RCPT TO:<%s>", rcpt[i]);   /* l10n-ignore: protocol or interchange text */
        if (!e) { int r = smtp_reply(c, NULL, 0); e = r < 0 ? r : r == 250 || r == 251 ? 0 : r >= 500 ? -EACCES : -EAGAIN; }
    }
    if (!e) e = sendf(c, "DATA");
    if (!e) e = smtp_expect(c, 354);
    if (!e) {
        size_t len = mime_strip_bcc(m, n);                 /* Bcc recipients stay hidden (RFC 5322 3.6.3) */
        e = send_block(c, m, len);
        if (!e) { int r = smtp_reply(c, NULL, 0); if (r < 0) { *uncertain = 1; e = r; } else e = r == 250 ? 0 : r >= 500 ? -EACCES : -EAGAIN; }
        else *uncertain = 1;                               /* part of the data may have reached the server */
    } else if (e == -EACCES || e == -EAGAIN) { int r = sendf(c, "RSET"); if (!r) (void)smtp_expect(c, 250); }
    free(rcpt); return e;
}
int smtp_send_outbox(struct mail_net *net, const struct mail_store *s, const struct mail_account *a, const char *password, struct mail_result *r)
{
    struct mail_summary *list; unsigned count; const char *outbox = mail_standard_folders[MAIL_OUTBOX];
    int e = store_list(s, outbox, &list, &count); if (e) return e;
    unsigned pending = 0; for (unsigned i = 0; i < count; i++) if (!(list[i].flags & MAIL_FLAG_UNCERTAIN)) pending++; else r->uncertain++;
    if (!pending) { free(list); return 0; }
    struct conn *c = malloc(sizeof(*c)); char *caps = calloc(1, 2048);
    if (!c || !caps) { free(c); free(caps); free(list); return -ENOMEM; }
    e = conn_open(c, net, a->smtp, a->smtp_port);
    if (!e) e = smtp_expect(c, 220);
    if (!e) {
        e = sendf(c, "EHLO ciukios");   /* l10n-ignore: protocol or interchange text */
        int code = e ? e : smtp_reply(c, caps, 2048);
        if (code == 500 || code == 502) { if (a->smtp_auth) e = -EOPNOTSUPP; else { e = sendf(c, "HELO ciukios"); if (!e) e = smtp_expect(c, 250); } }   /* l10n-ignore: protocol or interchange text */
        else e = code < 0 ? code : code == 250 ? 0 : -EPROTO;
    }
    if (!e && a->smtp_auth) e = smtp_auth(c, caps, a->user, password ? password : "");
    unsigned done = 0;
    for (unsigned i = 0; !e && i < count; i++) {
        if (list[i].flags & MAIL_FLAG_UNCERTAIN) continue;
        progress(net, done++, pending);
        char *m; size_t n; if ((e = store_read(s, outbox, list[i].file, &m, &n))) break;
        int uncertain = 0;
        e = smtp_one(c, a, m, n, &uncertain); free(m);
        if (uncertain) { (void)store_set_flags(s, outbox, list[i].file, list[i].flags | MAIL_FLAG_UNCERTAIN); r->uncertain++; break; }
        if (e) break;
        r->sent++;
        if ((e = store_move(s, outbox, list[i].file, mail_standard_folders[MAIL_SENT]))) break;
    }
    if (!e) { progress(net, pending, pending); e = sendf(c, "QUIT"); if (!e) e = smtp_expect(c, 221); }
    conn_close(c); free(c); free(caps); free(list); return e;
}

/* ---- NNTP ---- */
static int nntp_code(struct conn *c)
{
    int e = conn_line(c); if (e) return e;
    if (strlen(c->line) < 3 || c->line[0] < '1' || c->line[0] > '5') return -EPROTO;
    int code = atoi(c->line); if (code >= 400) remember_error(c); return code;
}
static int nntp_login(struct conn *c, const struct mail_account *a, const char *password)
{
    int e = sendf(c, "AUTHINFO USER %s", a->user); int code = e ? e : nntp_code(c);   /* l10n-ignore: protocol or interchange text */
    if (code == 381) { e = sendf(c, "AUTHINFO PASS %s", password ? password : ""); code = e ? e : nntp_code(c); }   /* l10n-ignore: protocol or interchange text */
    return code < 0 ? code : code == 281 ? 0 : -EPERM;
}
/* A command with one retry after authenticating on 480 (RFC 4643 2.2). */
static int nntp_cmd(struct conn *c, const struct mail_account *a, const char *password, const char *fmt, const char *arg)
{
    int e = sendf(c, fmt, arg); int code = e ? e : nntp_code(c);
    if (code == 480 && a->user[0]) { if ((e = nntp_login(c, a, password))) return e; e = sendf(c, fmt, arg); code = e ? e : nntp_code(c); }
    return code;
}
static int nntp_open(struct conn *c, struct mail_net *net, const struct mail_account *a, const char *password)
{
    int e = conn_open(c, net, a->server, a->port); if (e) return e;
    int code = nntp_code(c); if (code < 0) return code;
    if (code != 200 && code != 201) return -ECONNREFUSED;
    if (a->news_auth) return nntp_login(c, a, password);
    return 0;
}
static int nntp_quit(struct conn *c) { int e = sendf(c, "QUIT"); int code = e ? e : nntp_code(c); return code < 0 ? code : 0; }
static int write_news_file(const struct mail_store *s, const char *account, const char *leaf, const char *data, size_t n)
{
    char dir[512], path[600], tmp[620]; int e = store_news_dir(s, account, NULL, dir, sizeof(dir)); if (e) return e;
    snprintf(path, sizeof(path), "%s/%s", dir, leaf); snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600); if (fd < 0) return -errno;
    while (!e && n) { ssize_t w = write(fd, data, n); if (w < 0 && errno == EINTR) continue; if (w <= 0) e = w ? -errno : -EIO; else { data += w; n -= (size_t)w; } }
    if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno;
    if (!e && rename(tmp, path)) e = -errno;
    if (e) unlink(tmp);
    return e;
}
int nntp_list_groups(struct mail_net *net, const struct mail_store *s, const struct mail_account *a, const char *password, unsigned *count)
{
    struct conn *c = malloc(sizeof(*c)); if (!c) return -ENOMEM;
    struct buf b = {0}; int e = nntp_open(c, net, a, password); *count = 0;
    if (!e) { int code = nntp_cmd(c, a, password, "LIST%s", ""); e = code < 0 ? code : code == 215 ? 0 : -EACCES; }
    while (!e) {
        if ((e = conn_line(c))) break;
        if (!strcmp(c->line, ".")) break;
        char name[128]; if (sscanf(c->line, "%127s", name) != 1) continue;
        if ((e = put(&b, name, strlen(name))) || (e = put(&b, "\n", 1))) break;
        if (++*count % 500 == 0) progress(net, *count, 0);
    }
    if (!e) e = write_news_file(s, a->id, "groups.txt", b.data ? b.data : "", b.used);
    if (!e) e = nntp_quit(c);
    free(b.data); conn_close(c); free(c); return e;
}
int nntp_cached_groups(const struct mail_store *s, const char *account, const char *filter, char (*names)[128], unsigned cap)
{
    char dir[512], path[600]; int e = store_news_dir(s, account, NULL, dir, sizeof(dir)); if (e) return e;
    snprintf(path, sizeof(path), "%s/groups.txt", dir);
    FILE *f = fopen(path, "r"); if (!f) return errno == ENOENT ? 0 : -errno;
    unsigned n = 0; char line[160]; size_t fl = filter ? strlen(filter) : 0;
    while (n < cap && fgets(line, sizeof(line), f)) {
        char *nl = strchr(line, '\n'); if (nl) *nl = 0; if (!*line || strlen(line) >= 128) continue;
        int match = !fl;
        for (const char *p = line; !match && *p; p++) match = !strncasecmp(p, filter, fl);
        if (match) strcpy(names[n++], line);
    }
    fclose(f); return (int)n;
}
static int article_cached(const struct mail_store *s, const struct mail_account *a, const char *group, unsigned long number)
{
    char dir[512], path[600]; struct stat st;
    if (store_news_dir(s, a->id, group, dir, sizeof(dir))) return 0;
    snprintf(path, sizeof(path), "%s/%08lu.eml", dir, number); return !stat(path, &st);
}
int nntp_headers(struct mail_net *net, const struct mail_store *s, const struct mail_account *a, const char *password, const char *group, unsigned limit, struct mail_result *r)
{
    char folder[200]; snprintf(folder, sizeof(folder), "News/%s/%s", a->id, group);
    if (!store_valid_folder(folder)) return -EINVAL;
    struct conn *c = malloc(sizeof(*c)); if (!c) return -ENOMEM;
    int e = nntp_open(c, net, a, password); unsigned long first = 0, last = 0, total = 0;
    if (!e) {
        int code = nntp_cmd(c, a, password, "GROUP %s", group);   /* l10n-ignore: protocol or interchange text */
        if (code < 0) e = code; else if (code == 411) e = -ENOENT; else if (code != 211) e = -EACCES;
        else if (sscanf(c->line + 3, " %lu %lu %lu", &total, &first, &last) != 3) e = -EPROTO;
    }
    if (!e && total && last >= first) {
        unsigned long from = last - first + 1 > limit ? last - limit + 1 : first;
        char range[48]; snprintf(range, sizeof(range), "%lu-%lu", from, last);
        int code = nntp_cmd(c, a, password, "XOVER %s", range);   /* l10n-ignore: protocol or interchange text */
        if (code == 500) code = nntp_cmd(c, a, password, "OVER %s", range);   /* l10n-ignore: protocol or interchange text */
        if (code < 0) e = code; else if (code == 423 || code == 420) code = 0; else if (code != 224) e = -EACCES;
        char *article = malloc(4096); if (!article && !e) e = -ENOMEM;
        while (!e && code == 224) {
            if ((e = conn_line(c))) break;
            if (!strcmp(c->line, ".")) break;
            char *f[8]; unsigned k = 0; f[k++] = c->line;
            for (char *p = c->line; *p && k < 8; p++) if (*p == '\t') { *p = 0; f[k++] = p + 1; }
            if (k < 6) continue;
            for (unsigned i = 1; i < 6; i++) for (char *p = f[i]; *p; p++) if (*p == '\r' || *p == '\n') *p = ' ';
            unsigned long number = strtoul(f[0], NULL, 10);
            if (!number || number > 99999999ul || article_cached(s, a, group, number)) continue;
            int n = snprintf(article, 4096, "From: %s\r\nSubject: %s\r\nDate: %s\r\nMessage-ID: %s\r\nReferences: %s\r\nNewsgroups: %s\r\n\r\n", f[2], f[1], f[3], f[4], f[5], group);   /* l10n-ignore: protocol or interchange text */
            if (n < 0 || n >= 4096) continue;
            char file[24]; snprintf(file, sizeof(file), "%lu", number);
            if ((e = store_add(s, folder, article, (size_t)n, MAIL_FLAG_NEWS | MAIL_FLAG_PARTIAL, file))) break;
            r->articles++;
        }
        free(article);
    }
    if (!e) e = nntp_quit(c);
    conn_close(c); free(c); return e;
}
int nntp_article(struct mail_net *net, const struct mail_store *s, const struct mail_account *a, const char *password, const char *group, unsigned long number)
{
    char folder[200]; snprintf(folder, sizeof(folder), "News/%s/%s", a->id, group);
    if (!store_valid_folder(folder) || !number || number > 99999999ul) return -EINVAL;
    struct conn *c = malloc(sizeof(*c)); if (!c) return -ENOMEM;
    struct buf b = {0}; int e = nntp_open(c, net, a, password);
    if (!e) { int code = nntp_cmd(c, a, password, "GROUP %s", group); e = code < 0 ? code : code == 211 ? 0 : code == 411 ? -ENOENT : -EACCES; }   /* l10n-ignore: protocol or interchange text */
    if (!e) {
        char n[24]; snprintf(n, sizeof(n), "%lu", number);
        int code = nntp_cmd(c, a, password, "ARTICLE %s", n);   /* l10n-ignore: protocol or interchange text */
        e = code < 0 ? code : code == 220 ? 0 : code == 423 || code == 430 ? -ENOENT : -EACCES;
    }
    if (!e) e = read_block(c, &b);
    if (!e) {
        char file24[24], name[24]; snprintf(name, sizeof(name), "%08lu.eml", number);
        unsigned flags = store_flags(s, folder, name) & ~(unsigned)MAIL_FLAG_PARTIAL;
        snprintf(file24, sizeof(file24), "%lu", number);
        e = store_add(s, folder, b.data ? b.data : "", b.used, MAIL_FLAG_NEWS, file24);
        if (!e) e = store_set_flags(s, folder, name, flags);
    }
    if (!e) e = nntp_quit(c);
    free(b.data); conn_close(c); free(c); return e;
}
int nntp_post(struct mail_net *net, const struct mail_account *a, const char *password, const char *article, size_t n)
{
    char groups[256], from[256];
    if (mime_header_raw(article, n, "Newsgroups", groups, sizeof(groups)) || !groups[0] || mime_header_raw(article, n, "From", from, sizeof(from)) == -ENOENT) return -EDESTADDRREQ;
    struct conn *c = malloc(sizeof(*c)); if (!c) return -ENOMEM;
    int e = nntp_open(c, net, a, password), uncertain = 0;
    if (!e) { int code = nntp_cmd(c, a, password, "POST%s", ""); e = code < 0 ? code : code == 340 ? 0 : code == 440 ? -EROFS : -EACCES; }
    if (!e) { e = send_block(c, article, n); uncertain = 1; }
    if (!e) { int code = nntp_code(c); e = code < 0 ? code : code == 240 ? 0 : -EACCES; if (code >= 0) uncertain = 0; }
    if (!e) e = nntp_quit(c);
    conn_close(c); free(c);
    return e && uncertain ? -EINPROGRESS : e;   /* EINPROGRESS: the article may have been posted; never re-post automatically */
}
