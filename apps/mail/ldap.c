/* SPDX-License-Identifier: MIT
 * LDAPv3 directory search (RFC 4511 sections 4.1, 4.2 BindRequest, 4.5.1
 * SearchRequest, 4.5.2 SearchResultEntry/Done, 4.3 UnbindRequest; RFC 4515
 * substring filters; X.690 BER definite lengths). Windows 98's Address Book
 * and Find People search directory services by name and e-mail address
 * (Resource Kit chapter 22, "LDAP Support"). */
#include "ldap.h"
#include <errno.h>
#ifdef __CIUKIOS__
#include <ciuki/abi.h>   /* EPROTO and the other network errno values of the ABI */
#endif
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define LDAP_MESSAGE_MAX (1u << 20)
struct ber { unsigned char *p; size_t used, cap; size_t open[8]; unsigned depth; int error; };
static void byte(struct ber *b, unsigned char c) { if (b->used >= b->cap) b->error = -E2BIG; else b->p[b->used++] = c; }
static void start(struct ber *b, unsigned char tag)
{
    byte(b, tag); if (b->depth == 8) { b->error = -E2BIG; return; }
    b->open[b->depth++] = b->used; byte(b, 0);                  /* one length byte, widened by finish */
}
static void finish(struct ber *b)
{
    if (b->error || !b->depth) return;
    size_t at = b->open[--b->depth], n = b->used - at - 1;
    if (n < 128) { b->p[at] = (unsigned char)n; return; }
    unsigned k = n < 256 ? 1 : n < 65536 ? 2 : 3;
    if (b->used + k > b->cap) { b->error = -E2BIG; return; }
    memmove(b->p + at + 1 + k, b->p + at + 1, n); b->used += k;
    b->p[at] = (unsigned char)(0x80 | k);
    for (unsigned i = 0; i < k; i++) b->p[at + 1 + i] = (unsigned char)(n >> (8 * (k - 1 - i)));
}
static void octets(struct ber *b, unsigned char tag, const char *s, size_t n) { start(b, tag); for (size_t i = 0; i < n; i++) byte(b, (unsigned char)s[i]); finish(b); }
static void string(struct ber *b, unsigned char tag, const char *s) { octets(b, tag, s, strlen(s)); }
static void integer(struct ber *b, unsigned char tag, unsigned v)
{
    unsigned char tmp[5]; unsigned k = 0;
    do { tmp[k++] = (unsigned char)(v & 0xff); v >>= 8; } while (v);
    if (tmp[k - 1] & 0x80) tmp[k++] = 0;                         /* stay positive */
    start(b, tag); while (k) byte(b, tmp[--k]); finish(b);
}
static int bind_request(unsigned id, const char *user, const char *password, unsigned char *out, size_t cap)
{
    struct ber b = {.p = out, .cap = cap};
    start(&b, 0x30); integer(&b, 0x02, id);
    start(&b, 0x60); integer(&b, 0x02, 3); string(&b, 0x04, user ? user : ""); string(&b, 0x80, password ? password : ""); finish(&b);
    finish(&b); return b.error ? b.error : (int)b.used;
}
/* (|(cn=*q*)(sn=q*)(givenName=q*)(mail=q*)): a substring search on the name fields of Find People. */
int ldap_encode_search(unsigned id, const struct ldap_directory *d, const char *query, unsigned char *out, size_t cap)
{
    struct ber b = {.p = out, .cap = cap};
    start(&b, 0x30); integer(&b, 0x02, id);
    start(&b, 0x63);
    string(&b, 0x04, d->base); integer(&b, 0x0a, 2); integer(&b, 0x0a, 0);
    integer(&b, 0x02, d->max_results ? d->max_results : 100); integer(&b, 0x02, d->timeout_s ? d->timeout_s : 60);
    start(&b, 0x01); byte(&b, 0); finish(&b);
    start(&b, 0xa1);
    static const char *const attributes[] = {"cn", "sn", "givenName", "mail"};   /* l10n-ignore */
    for (unsigned i = 0; i < 4; i++) {
        start(&b, 0xa4); string(&b, 0x04, attributes[i]); start(&b, 0x30);
        if (!i) string(&b, 0x81, query); else string(&b, 0x80, query);
        finish(&b); finish(&b);
    }
    finish(&b);
    start(&b, 0x30);
    static const char *const wanted[] = {"cn", "mail", "givenName", "sn", "telephoneNumber", "homePhone", "mobile", "facsimileTelephoneNumber", /* l10n-ignore */
        "o", "ou", "title", "street", "l", "st", "postalCode", "c", "labeledURI", "description"};
    for (unsigned i = 0; i < sizeof(wanted) / sizeof(wanted[0]); i++) string(&b, 0x04, wanted[i]);
    finish(&b);
    finish(&b); finish(&b);
    return b.error ? b.error : (int)b.used;
}
/* ---- decoding ---- */
struct tlv { unsigned char tag; const unsigned char *v; size_t n; };
static int tlv(const unsigned char **p, const unsigned char *end, struct tlv *t)
{
    if (end - *p < 2) return -EPROTO;
    t->tag = *(*p)++; size_t n = *(*p)++;
    if (n & 0x80) {
        unsigned k = n & 0x7f; if (!k || k > 4 || end - *p < (ptrdiff_t)k) return -EPROTO;
        n = 0; for (unsigned i = 0; i < k; i++) n = n << 8 | *(*p)++;
    }
    if (n > (size_t)(end - *p)) return -EPROTO;
    t->v = *p; t->n = n; *p += n; return 0;
}
static unsigned number(const struct tlv *t) { unsigned v = 0; for (size_t i = 0; i < t->n && i < 4; i++) v = v << 8 | t->v[i]; return v; }
struct ldap_conn { struct mail_net *net; int fd; };
static uint64_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000; }
static int io_wait(struct ldap_conn *c, short events, uint64_t end)
{
    for (;;) {
        if (c->net->cancel && *c->net->cancel) return -ECANCELED;
        uint64_t t = now_ms(); if (t >= end) return -ETIMEDOUT;
        struct pollfd p = {c->fd, events, 0}; int n = poll(&p, 1, (int)(end - t > 100 ? 100 : end - t));
        if (n < 0) { if (errno == EINTR) continue; return -errno; }
        if (n && (p.revents & (events | POLLHUP))) return 0;
        if (n && (p.revents & (POLLERR | POLLNVAL))) return -ECONNRESET;
    }
}
static int send_all(struct ldap_conn *c, const unsigned char *p, size_t n, uint64_t end)
{
    while (n) {
        int e = io_wait(c, POLLOUT, end); if (e) return e;
        ssize_t w = send(c->fd, p, n, MSG_NOSIGNAL);
        if (w < 0) { if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue; return -errno; }
        if (!w) return -EPIPE; p += w; n -= (size_t)w;
    }
    return 0;
}
static int recv_all(struct ldap_conn *c, unsigned char *p, size_t n, uint64_t end)
{
    while (n) {
        int e = io_wait(c, POLLIN, end); if (e) return e;
        ssize_t r = recv(c->fd, p, n, 0);
        if (r < 0) { if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue; return -errno; }
        if (!r) return -ECONNRESET; p += r; n -= (size_t)r;
    }
    return 0;
}
/* One LDAPMessage into buf; *size its length. */
static int read_message(struct ldap_conn *c, unsigned char *buf, size_t *size, uint64_t end)
{
    int e = recv_all(c, buf, 2, end); if (e) return e;
    if (buf[0] != 0x30) return -EPROTO;
    size_t n = buf[1], head = 2;
    if (n & 0x80) {
        unsigned k = n & 0x7f; if (!k || k > 4) return -EPROTO;
        if ((e = recv_all(c, buf + 2, k, end))) return e;
        n = 0; for (unsigned i = 0; i < k; i++) n = n << 8 | buf[2 + i]; head += k;
    }
    if (n > LDAP_MESSAGE_MAX - head) return -EMSGSIZE;
    if ((e = recv_all(c, buf + head, n, end))) return e;
    *size = head + n; return 0;
}
/* LDAPResult: resultCode ENUMERATED, matchedDN, diagnosticMessage. */
static int result_code(const struct tlv *op, char *message, size_t cap)
{
    const unsigned char *p = op->v, *end = op->v + op->n; struct tlv code, dn, diagnostic;
    if (tlv(&p, end, &code) || code.tag != 0x0a || tlv(&p, end, &dn) || tlv(&p, end, &diagnostic)) return -EPROTO;
    if (message && cap) { size_t k = diagnostic.n < cap - 1 ? diagnostic.n : cap - 1; memcpy(message, diagnostic.v, k); message[k] = 0; }
    return (int)number(&code);
}
static void entry(const struct tlv *op, struct wab_contact *w)
{
    const unsigned char *p = op->v, *end = op->v + op->n; struct tlv dn, attrs;
    memset(w, 0, sizeof(*w));
    if (tlv(&p, end, &dn) || tlv(&p, end, &attrs) || attrs.tag != 0x30) return;
    for (const unsigned char *a = attrs.v, *ae = attrs.v + attrs.n; a < ae;) {
        struct tlv partial, type, vals; if (tlv(&a, ae, &partial) || partial.tag != 0x30) return;
        const unsigned char *q = partial.v, *qe = partial.v + partial.n;
        if (tlv(&q, qe, &type) || type.tag != 0x04 || type.n >= 64 || tlv(&q, qe, &vals) || vals.tag != 0x31) return;
        char name[64]; memcpy(name, type.v, type.n); name[type.n] = 0;
        for (const unsigned char *v = vals.v, *ve = vals.v + vals.n; v < ve;) {
            struct tlv value; if (tlv(&v, ve, &value) || value.tag != 0x04) return;
            char text[512]; size_t k = value.n < sizeof(text) - 1 ? value.n : sizeof(text) - 1;
            memcpy(text, value.v, k); text[k] = 0;
            if (memchr(text, 0, k)) continue;                    /* binary values (photos, certificates) are not text */
            wab_attribute(w, name, text);
        }
    }
}
int ldap_search(struct mail_net *net, const struct ldap_directory *d, const char *password, const char *query,
                struct wab_contact *out, unsigned cap, unsigned *count)
{
    *count = 0; net->error[0] = 0;
    if (!ldap_directory_valid(d) || !query || !*query || strlen(query) > 120) return -EINVAL;
    for (const char *q = query; *q; q++) if ((unsigned char)*q < 32 || strchr("*()\\", *q)) return -EINVAL;   /* RFC 4515 specials are not typed into Find People */
    unsigned char *buf = malloc(LDAP_MESSAGE_MAX + 8); if (!buf) return -ENOMEM;
    struct ldap_conn c = {net, -1};
    uint64_t end = now_ms() + (d->timeout_s ? d->timeout_s : 60) * 1000ull;
    int e = net->connect(net->ctx, d->server, d->port ? d->port : 389, &c.fd);
    if (!e) { int f = fcntl(c.fd, F_GETFL, 0); if (f < 0 || fcntl(c.fd, F_SETFL, f | O_NONBLOCK) < 0) e = -errno; }
    if (!e) { int n = bind_request(1, d->user, d->user[0] ? password : "", buf, 4096); e = n < 0 ? n : send_all(&c, buf, (size_t)n, end); memset(buf, 0, 4096); }
    size_t size;
    if (!e) e = read_message(&c, buf, &size, end);
    if (!e) {
        const unsigned char *p = buf, *stop = buf + size; struct tlv msg, id, op;
        if (tlv(&p, stop, &msg)) e = -EPROTO;
        else { const unsigned char *q = msg.v, *qe = msg.v + msg.n;
            if (tlv(&q, qe, &id) || number(&id) != 1 || tlv(&q, qe, &op) || op.tag != 0x61) e = -EPROTO;
            else { int r = result_code(&op, net->error, sizeof(net->error)); e = r < 0 ? r : r == 0 ? 0 : r == 49 || r == 48 ? -EPERM : -EACCES; } }
    }
    if (!e) { int n = ldap_encode_search(2, d, query, buf, 8192); e = n < 0 ? n : send_all(&c, buf, (size_t)n, end); }
    struct wab_contact *w = malloc(sizeof(*w)); if (!w && !e) e = -ENOMEM;
    for (int done = 0; !e && !done;) {
        if ((e = read_message(&c, buf, &size, end))) break;
        const unsigned char *p = buf, *stop = buf + size; struct tlv msg, id, op;
        if (tlv(&p, stop, &msg)) { e = -EPROTO; break; }
        const unsigned char *q = msg.v, *qe = msg.v + msg.n;
        if (tlv(&q, qe, &id) || tlv(&q, qe, &op)) { e = -EPROTO; break; }
        if (number(&id) != 2) continue;                           /* unsolicited notifications */
        if (op.tag == 0x64) { entry(&op, w); if ((w->display[0] || w->email[0]) && *count < cap) out[(*count)++] = *w; }
        else if (op.tag == 0x65) {
            int r = result_code(&op, net->error, sizeof(net->error));
            /* sizeLimitExceeded (4) and timeLimitExceeded (3) still return the entries found. */
            e = r < 0 ? r : r == 0 || r == 3 || r == 4 ? 0 : r == 32 ? 0 : -EACCES; done = 1;
        } else if (op.tag != 0x73) { e = -EPROTO; break; }
    }
    if (c.fd >= 0) {
        if (!e) { static const unsigned char unbind[] = {0x30, 0x05, 0x02, 0x01, 0x03, 0x42, 0x00}; (void)send_all(&c, unbind, sizeof(unbind), now_ms() + 1000); }
        close(c.fd);
    }
    free(w); free(buf); return e;
}
int ldap_directory_valid(const struct ldap_directory *d)
{
    const char *f[] = {d->name, d->server, d->base, d->user}; size_t caps[] = {sizeof(d->name), sizeof(d->server), sizeof(d->base), sizeof(d->user)};
    for (unsigned i = 0; i < 4; i++) { if (!memchr(f[i], 0, caps[i])) return 0; for (const unsigned char *p = (const void *)f[i]; *p; p++) if (*p < 32 || *p == 127) return 0; }
    return d->name[0] && d->server[0] && !strpbrk(d->server, " /\\") && d->port < 65536 && d->timeout_s <= 600 && d->max_results <= 1000;
}
#define DIRECTORIES_HEADER "CiukiOS Directory Services 1\n"   /* l10n-ignore */
int ldap_directories_load(const char *directory, struct ldap_directory *out, unsigned cap)
{
    char path[320]; if (snprintf(path, sizeof(path), "%s/directories.cfg", directory) >= (int)sizeof(path)) return -ENAMETOOLONG;
    FILE *f = fopen(path, "r"); if (!f) return errno == ENOENT ? 0 : -errno;
    char line[700]; int n = 0, e = 0;
    if (!fgets(line, sizeof(line), f) || strcmp(line, DIRECTORIES_HEADER)) e = -EINVAL;
    while (!e && fgets(line, sizeof(line), f)) {
        char *nl = strchr(line, '\n'); if (!nl) { e = -EINVAL; break; } *nl = 0;
        if ((unsigned)n >= cap) { e = -EFBIG; break; }
        struct ldap_directory *d = &out[n]; memset(d, 0, sizeof(*d));
        char *t[7]; unsigned k = 0; t[k++] = line;
        for (char *p = line; *p && k < 7; p++) if (*p == '\t') { *p = 0; t[k++] = p + 1; }
        if (k != 7 || strlen(t[0]) >= sizeof(d->name) || strlen(t[1]) >= sizeof(d->server) || strlen(t[3]) >= sizeof(d->base) || strlen(t[4]) >= sizeof(d->user)) { e = -EINVAL; break; }
        strcpy(d->name, t[0]); strcpy(d->server, t[1]); d->port = (unsigned)strtoul(t[2], NULL, 10); strcpy(d->base, t[3]); strcpy(d->user, t[4]);
        d->timeout_s = (unsigned)strtoul(t[5], NULL, 10); d->max_results = (unsigned)strtoul(t[6], NULL, 10);
        if (!ldap_directory_valid(d)) { e = -EINVAL; break; }
        n++;
    }
    fclose(f); return e ? e : n;
}
int ldap_directories_save(const char *directory, const struct ldap_directory *d, unsigned count)
{
    char path[320], tmp[340];
    if (snprintf(path, sizeof(path), "%s/directories.cfg", directory) >= (int)sizeof(path)) return -ENAMETOOLONG;
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    for (unsigned i = 0; i < count; i++) if (!ldap_directory_valid(&d[i])) return -EINVAL;
    FILE *f = fopen(tmp, "w"); if (!f) return -errno;
    int e = fputs(DIRECTORIES_HEADER, f) < 0 ? -EIO : 0;
    for (unsigned i = 0; !e && i < count; i++)
        if (fprintf(f, "%s\t%s\t%u\t%s\t%s\t%u\t%u\n", d[i].name, d[i].server, d[i].port, d[i].base, d[i].user, d[i].timeout_s, d[i].max_results) < 0) e = -EIO;
    if (!e && fflush(f)) e = -errno;
    if (!e && fsync(fileno(f))) e = -errno;
    if (fclose(f) && !e) e = -errno;
    if (!e && rename(tmp, path)) e = -errno;
    if (e) unlink(tmp);
    return e;
}
