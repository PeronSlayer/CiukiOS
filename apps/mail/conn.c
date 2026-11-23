/* SPDX-License-Identifier: MIT
 * Mail and News line transport (NW-9): plain or TLS connections with a
 * deadline per reply and the job's cancel flag checked between waits. */
#include "conn.h"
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
#include <sys/socket.h>
#include <unistd.h>

void mail_erase(void *p, size_t n) { volatile unsigned char *v = p; while (n--) *v++ = 0; }
static int cancelled(struct conn *c) { return c->net->cancel && *c->net->cancel; }
static uint64_t deadline(struct conn *c) { return mail_now_ms() + (c->net->timeout_ms ? c->net->timeout_ms : 30000); }
static struct mail_tls_wait tls_wait(struct conn *c) { return (struct mail_tls_wait){c->net->cancel, deadline(c), c->net->error, sizeof(c->net->error)}; }
static int wait_fd(struct conn *c, short events, uint64_t end)
{
    for (;;) {
        if (cancelled(c)) return -ECANCELED;
        uint64_t t = mail_now_ms(); if (t >= end) return -ETIMEDOUT;
        struct pollfd p = {c->fd, events, 0}; int n = poll(&p, 1, (int)(end - t > 100 ? 100 : end - t));
        if (n < 0) { if (errno == EINTR) continue; return -errno; }
        if (n && (p.revents & (events | POLLHUP))) return 0;
        if (n && (p.revents & (POLLERR | POLLNVAL))) return -ECONNRESET;
    }
}
int mail_conn_send(struct conn *c, const char *p, size_t n)
{
    if (c->tls) { struct mail_tls_wait w = tls_wait(c); return mail_tls_send(c->tls, c->fd, p, n, &w); }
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
/* Refills c->in from the socket or the TLS engine. */
static int fill(struct conn *c, uint64_t end)
{
    if (c->tls) {
        struct mail_tls_wait w = tls_wait(c); w.end_ms = end;
        long r = mail_tls_recv(c->tls, c->fd, c->in, sizeof(c->in), &w); if (r < 0) return (int)r;
        c->at = 0; c->used = (size_t)r; return 0;
    }
    for (;;) {
        int e = wait_fd(c, POLLIN, end); if (e) return e;
        ssize_t r = recv(c->fd, c->in, sizeof(c->in), 0);
        if (r < 0) { if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue; return -errno; }
        if (!r) return -ECONNRESET;
        c->at = 0; c->used = (size_t)r; return 0;
    }
}
/* One CRLF line (bare LF tolerated) into c->line, without the line end. */
int mail_conn_line(struct conn *c)
{
    uint64_t end = deadline(c); size_t n = 0;
    for (;;) {
        if (c->at == c->used) { int e = fill(c, end); if (e) return e; }
        char ch = c->in[c->at++];
        if (ch == '\n') { if (n && c->line[n - 1] == '\r') n--; c->line[n] = 0; return 0; }
        if (!ch) return -EPROTO;
        if (n + 1 >= sizeof(c->line)) return -EMSGSIZE;
        c->line[n++] = ch;
    }
}
int mail_conn_wait(struct conn *c, unsigned ms)
{
    if (c->at < c->used || (c->tls && mail_tls_pending(c->tls))) return 1;
    struct pollfd p = {c->fd, POLLIN, 0};
    int n = poll(&p, 1, (int)ms);
    if (n < 0) return errno == EINTR ? 0 : -errno;
    if (n && (p.revents & (POLLERR | POLLNVAL)) && !(p.revents & (POLLIN | POLLHUP))) return -ECONNRESET;
    return n > 0;
}
int mail_conn_wait_any(struct conn *const *c, unsigned count, unsigned ms, uint32_t *ready)
{
    struct pollfd p[32]; unsigned index[32], n = 0;
    *ready = 0;
    if (count > 32) return -EINVAL;
    for (unsigned i = 0; i < count; i++) {
        if (!c[i] || c[i]->fd < 0) continue;
        if (c[i]->at < c[i]->used || (c[i]->tls && mail_tls_pending(c[i]->tls))) *ready |= 1u << i;
        p[n] = (struct pollfd){c[i]->fd, POLLIN, 0}; index[n++] = i;
    }
    if (*ready) return 1;
    if (!n) return -EBADF;
    int got = poll(p, n, (int)ms);
    if (got < 0) return errno == EINTR ? 0 : -errno;
    for (unsigned k = 0; k < n; k++) if (p[k].revents) *ready |= 1u << index[k];
    return *ready != 0;
}
int mail_conn_bytes(struct conn *c, char *out, size_t n)
{
    uint64_t end = deadline(c);
    while (n) {
        if (c->at == c->used) { int e = fill(c, end); if (e) return e; }
        size_t k = c->used - c->at < n ? c->used - c->at : n;
        memcpy(out, c->in + c->at, k); c->at += k; out += k; n -= k;
    }
    return 0;
}
int mail_sendf(struct conn *c, const char *fmt, ...)
{
    char line[600]; va_list ap; va_start(ap, fmt); int n = vsnprintf(line, sizeof(line), fmt, ap); va_end(ap);
    if (n < 0 || (size_t)n + 2 >= sizeof(line)) { mail_erase(line, sizeof(line)); return -E2BIG; }
    if (memchr(line, '\r', (size_t)n) || memchr(line, '\n', (size_t)n)) { mail_erase(line, sizeof(line)); return -EINVAL; }
    memcpy(line + n, "\r\n", 2);
    int e = mail_conn_send(c, line, (size_t)n + 2); mail_erase(line, sizeof(line)); return e;
}
void mail_remember_error(struct conn *c) { snprintf(c->net->error, sizeof(c->net->error), "%s", c->line); }
int mail_put(struct mail_buf *b, const char *s, size_t n)
{
    if (b->used + n + 1 > MIME_MESSAGE_MAX) return -EFBIG;
    if (b->used + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 8192; while (cap < b->used + n + 1) cap *= 2;
        char *d = realloc(b->data, cap); if (!d) return -ENOMEM; b->data = d; b->cap = cap;
    }
    memcpy(b->data + b->used, s, n); b->used += n; b->data[b->used] = 0; return 0;
}
/* A dot-terminated multi-line block, dot-unstuffed, lines ending CRLF. */
int mail_read_block(struct conn *c, struct mail_buf *b)
{
    for (;;) {
        int e = mail_conn_line(c); if (e) return e;
        const char *l = c->line;
        if (l[0] == '.') { if (!l[1]) return 0; l++; }
        if ((e = mail_put(b, l, strlen(l))) || (e = mail_put(b, "\r\n", 2))) return e;
    }
}
/* Sends a message as a dot-stuffed block with CRLF line ends, then ".". */
int mail_send_block(struct conn *c, const char *m, size_t n)
{
    char *out = malloc(16384); if (!out) return -ENOMEM;
    size_t o = 0, column = 0; int e = 0;
    for (size_t i = 0; i < n && !e; i++) {
        if (m[i] == '\r' && i + 1 < n && m[i + 1] == '\n') continue;
        if (o + 4 >= 16384) { e = mail_conn_send(c, out, o); o = 0; if (e) break; }
        if (m[i] == '\n' || m[i] == '\r') { out[o++] = '\r'; out[o++] = '\n'; column = 0; continue; }
        if (!m[i]) { e = -EPROTO; break; }
        if (!column && m[i] == '.') out[o++] = '.';
        if (++column > 998) { e = -EMSGSIZE; break; }
        out[o++] = m[i];
    }
    if (!e && n && m[n - 1] != '\n') { out[o++] = '\r'; out[o++] = '\n'; }
    if (!e) { memcpy(out + o, ".\r\n", 3); o += 3; e = mail_conn_send(c, out, o); }
    free(out); return e;
}
int mail_conn_open(struct conn *c, struct mail_net *net, const char *host, unsigned port, int security)
{
    memset(c, 0, sizeof(*c)); c->net = net; c->fd = -1; net->error[0] = 0;
    if (strlen(host) >= sizeof(c->host)) return -EINVAL;
    strcpy(c->host, host);
    if (net->cancel && *net->cancel) return -ECANCELED;
    int e = net->connect(net->ctx, host, port, &c->fd); if (e) return e;
    int flags = fcntl(c->fd, F_GETFL, 0);
    if (flags < 0 || fcntl(c->fd, F_SETFL, flags | O_NONBLOCK) < 0) { e = -errno; close(c->fd); c->fd = -1; return e; }
    if (security == MAIL_SECURITY_SSL) e = mail_conn_starttls(c);
    return e;
}
int mail_conn_starttls(struct conn *c)
{
    if (c->tls) return -EPROTO;
    /* Anything the server sent after accepting the upgrade arrived in clear
     * text and could be an injected reply: refuse instead of using it. */
    if (c->at != c->used) { snprintf(c->net->error, sizeof(c->net->error), "STARTTLS"); return -EPROTO; }
    struct mail_tls_wait w = tls_wait(c);
    return mail_tls_start(&c->tls, c->fd, c->host, &w);
}
void mail_conn_close(struct conn *c)
{
    mail_tls_free(c->tls); c->tls = NULL;
    if (c->fd >= 0) close(c->fd);
    c->fd = -1; mail_erase(c->line, sizeof(c->line)); mail_erase(c->in, sizeof(c->in));
}
void mail_progress(struct mail_net *n, unsigned done, unsigned total) { if (n->progress) n->progress(n->progress_ctx, done, total); }
