/* net7 (NW-9): Mail and News model with real sockets and scripted peers:
 * MIME parsing/composition, the local store, POP3/SMTP/NNTP sessions, the
 * Windows Address Book interchange formats and the LDAP directory search.
 * Built with ASan/UBSan and leak detection by test_mail_news.py.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/mail/mime.h"
#include "../../../apps/mail/store.h"
#include "../../../apps/mail/session.h"
#include "../../../apps/mail/wab.h"
#include "../../../apps/mail/ldap.h"
#include "../../../apps/mail/secure.h"
#include "../../../apps/mail/mail_html.h"   /* fx-mail round 3: Content-Location resources */
#include <bearssl.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <stdbool.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #x); abort(); } } while (0)
static char root[512];

/* ---- scripted peers, optionally behind a BearSSL server (NW-9 TLS) ---- */
struct peer { int fd; void (*script)(struct peer *); char log[65536]; size_t log_used; char data[65536]; size_t data_used; int option;
              int implicit_tls, certificate; br_ssl_server_context *srv; unsigned char *srv_io; };
bool ciuki_host_clock_rtc(void) { return true; }   /* the host clock stands in for a qualified RTC */
static br_x509_certificate server_chain[2]; static br_skey_decoder_context server_key[2];
static void peer_log(struct peer *p, const char *s)
{ size_t k = strlen(s); if (p->log_used + k + 2 < sizeof(p->log)) { memcpy(p->log + p->log_used, s, k); p->log_used += k; p->log[p->log_used++] = '\n'; p->log[p->log_used] = 0; } }
/* Runs the server engine on the blocking socket until it holds plaintext
 * (in) or can take more (out); -1 when the connection is closed. */
static int srv_until(struct peer *p, int in)
{
    br_ssl_engine_context *e = &p->srv->eng;
    for (;;) {
        unsigned st = br_ssl_engine_current_state(e); size_t n; unsigned char *b;
        if (st & BR_SSL_CLOSED) return -1;
        if (st & BR_SSL_SENDREC) { b = br_ssl_engine_sendrec_buf(e, &n); ssize_t w = send(p->fd, b, n, MSG_NOSIGNAL); if (w <= 0) return -1; br_ssl_engine_sendrec_ack(e, (size_t)w); continue; }
        if (in ? (st & BR_SSL_RECVAPP) : (st & BR_SSL_SENDAPP)) return 0;
        if (st & BR_SSL_RECVREC) { b = br_ssl_engine_recvrec_buf(e, &n); ssize_t r = recv(p->fd, b, n, 0); if (r <= 0) return -1; br_ssl_engine_recvrec_ack(e, (size_t)r); continue; }
        return -1;
    }
}
static void peer_tls(struct peer *p)
{
    p->srv = calloc(1, sizeof(*p->srv)); p->srv_io = malloc(BR_SSL_BUFSIZE_BIDI); CHECK(p->srv && p->srv_io);
    int k = p->certificate;
    br_ssl_server_init_full_ec(p->srv, &server_chain[k], 1, BR_KEYTYPE_EC, br_skey_decoder_get_ec(&server_key[k]));
    br_ssl_engine_set_buffer(&p->srv->eng, p->srv_io, BR_SSL_BUFSIZE_BIDI, 1);
    unsigned char seed[32]; for (unsigned i = 0; i < 32; i++) seed[i] = (unsigned char)(rand() ^ (int)i);   /* pinned BearSSL has no OS seeder */
    br_ssl_engine_inject_entropy(&p->srv->eng, seed, sizeof(seed));
    CHECK(br_ssl_server_reset(p->srv)); peer_log(p, "[TLS]");
}
static int peer_getc(struct peer *p, char *c)
{
    if (!p->srv) return recv(p->fd, c, 1, 0) == 1 ? 0 : -1;
    if (srv_until(p, 1)) return -1;
    size_t n; unsigned char *b = br_ssl_engine_recvapp_buf(&p->srv->eng, &n); *c = (char)b[0]; br_ssl_engine_recvapp_ack(&p->srv->eng, 1); return 0;
}
static int peer_line(struct peer *p, char *out, size_t cap)
{
    size_t n = 0;
    for (;;) {
        char c; if (peer_getc(p, &c)) return -1;
        if (c == '\n') { if (n && out[n - 1] == '\r') n--; out[n] = 0;
            size_t k = strlen(out); if (p->log_used + k + 2 < sizeof(p->log)) { memcpy(p->log + p->log_used, out, k); p->log_used += k; p->log[p->log_used++] = '\n'; p->log[p->log_used] = 0; }
            return 0; }
        if (n + 1 < cap) out[n++] = c;
    }
}
static void peer_write(struct peer *p, const char *s, size_t n)
{
    if (!p->srv) { CHECK(send(p->fd, s, n, MSG_NOSIGNAL) == (ssize_t)n); return; }
    while (n) {
        if (srv_until(p, 0)) return;                               /* the client gave up (refused certificate) */
        size_t room; unsigned char *b = br_ssl_engine_sendapp_buf(&p->srv->eng, &room);
        size_t k = n < room ? n : room; memcpy(b, s, k); br_ssl_engine_sendapp_ack(&p->srv->eng, k); s += k; n -= k;
    }
    br_ssl_engine_flush(&p->srv->eng, 0); (void)srv_until(p, 0);
}
static void peer_send(struct peer *p, const char *s) { peer_write(p, s, strlen(s)); }
static void peer_data(struct peer *p)
{
    char line[2048];
    while (!peer_line(p, line, sizeof(line)) && strcmp(line, ".")) {
        size_t k = strlen(line); CHECK(p->data_used + k + 3 < sizeof(p->data));
        memcpy(p->data + p->data_used, line, k); p->data_used += k; memcpy(p->data + p->data_used, "\r\n", 2); p->data_used += 2; p->data[p->data_used] = 0;
    }
}
static void *peer_main(void *arg)
{
    struct peer *p = arg; if (p->implicit_tls) peer_tls(p);
    p->script(p); shutdown(p->fd, SHUT_RDWR); close(p->fd);
    free(p->srv); free(p->srv_io); p->srv = NULL; p->srv_io = NULL; return NULL;
}
struct net_ctx { int fd; const char *host; unsigned port; unsigned connects; };
static int test_connect(void *ctx, const char *host, unsigned port, int *fd)
{
    struct net_ctx *n = ctx; n->connects++;
    if (n->fd < 0) return -ECONNREFUSED;
    CHECK(!strcmp(host, n->host) && port == n->port);
    *fd = n->fd; n->fd = -1; return 0;
}
static pthread_t thread;
static struct mail_net start_peer(struct peer *p, struct net_ctx *ctx, const char *host, unsigned port, void (*script)(struct peer *), int option)
{
    int sv[2]; CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, sv));
    memset(p, 0, sizeof(*p)); p->fd = sv[1]; p->script = script; p->option = option;
    *ctx = (struct net_ctx){sv[0], host, port, 0};
    CHECK(!pthread_create(&thread, NULL, peer_main, p));
    return (struct mail_net){.connect = test_connect, .ctx = ctx, .timeout_ms = 5000};
}
static void join_peer(void) { pthread_join(thread, NULL); }
/* fx-mail round 3: two scripted IMAP peers at once (imap.test and imap2.test), options select their IDLE behaviour. */
struct multi_ctx { int fd[2]; const char *host[2]; unsigned connects; };
static int multi_connect(void *ctx, const char *host, unsigned port, int *fd)
{
    struct multi_ctx *m = ctx; (void)port;
    for (int i = 0; i < 2; i++) if (m->fd[i] >= 0 && !strcmp(host, m->host[i])) { *fd = m->fd[i]; m->fd[i] = -1; m->connects++; return 0; }
    return -ECONNREFUSED;
}
static void imap_script(struct peer *p);
static struct mail_net start_two(struct peer *p, struct peer *q, struct multi_ctx *ctx, pthread_t *other, int option_p, int option_q)
{
    int a[2], b[2]; CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, a) && !socketpair(AF_UNIX, SOCK_STREAM, 0, b));
    memset(p, 0, sizeof(*p)); p->fd = a[1]; p->script = imap_script; p->option = option_p;
    memset(q, 0, sizeof(*q)); q->fd = b[1]; q->script = imap_script; q->option = option_q;
    *ctx = (struct multi_ctx){{a[0], b[0]}, {"imap.test", "imap2.test"}, 0};
    CHECK(!pthread_create(&thread, NULL, peer_main, p) && !pthread_create(other, NULL, peer_main, q));
    return (struct mail_net){.connect = multi_connect, .ctx = ctx, .timeout_ms = 5000};
}
static struct mail_net start_tls_peer(struct peer *p, struct net_ctx *ctx, const char *host, unsigned port, void (*script)(struct peer *), int option, int implicit, int certificate)
{
    int sv[2]; CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, sv));
    memset(p, 0, sizeof(*p)); p->fd = sv[1]; p->script = script; p->option = option; p->implicit_tls = implicit; p->certificate = certificate;
    *ctx = (struct net_ctx){sv[0], host, port, 0};
    CHECK(!pthread_create(&thread, NULL, peer_main, p));
    return (struct mail_net){.connect = test_connect, .ctx = ctx, .timeout_ms = 5000};
}

/* ---- MIME ---- */
static void test_mime(void)
{
    static const char m1[] =
        "Received: x\r\nFrom: =?ISO-8859-1?Q?Andr=E9?= Pirard <andre@example.test>\r\n"
        "Subject: =?UTF-8?B?Q2lhbyDDqA==?=\r\n =?UTF-8?Q?_mondo?= plain\r\nDate: Wed, 11 Nov 2026 18:30:00 +0100\r\n"
        "MIME-Version: 1.0\r\nContent-Type: multipart/mixed; boundary=\"outer\"\r\n\r\npreamble\r\n"
        "--outer\r\nContent-Type: multipart/alternative; boundary=inner\r\n\r\n"
        "--inner\r\nContent-Type: text/plain; charset=iso-8859-1\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\n"
        "Caff=E8 e una riga lunga che=\r\n continua.\r\n"
        "--inner\r\nContent-Type: text/html\r\n\r\n<p>Hi &amp; bye</p>\r\n--inner--\r\n"
        "--outer\r\nContent-Type: application/octet-stream; name=\"data.bin\"\r\nContent-Transfer-Encoding: base64\r\n"
        "Content-Disposition: attachment; filename*=utf-8''r%C3%A9sum%C3%A9.bin\r\n\r\nAAEC/w==\r\n--outer--\r\nepilogue\r\n";
    size_t n = sizeof(m1) - 1; char v[256];
    CHECK(!mime_header(m1, n, "from", v, sizeof(v)) && !strcmp(v, "Andr\xc3\xa9 Pirard <andre@example.test>"));
    CHECK(!mime_header(m1, n, "Subject", v, sizeof(v)) && !strcmp(v, "Ciao \xc3\xa8 mondo plain"));
    CHECK(mime_header(m1, n, "Cc", v, sizeof(v)) == -ENOENT);
    struct mime_part parts[MIME_PARTS]; int k = mime_parts(m1, n, parts, MIME_PARTS);
    CHECK(k == 3 && !strcmp(parts[0].type, "text/plain") && !strcmp(parts[1].type, "text/html") && parts[2].attachment);
    CHECK(!strcmp(parts[2].name, "r\xc3\xa9sum\xc3\xa9.bin"));
    char *out; size_t len;
    CHECK(!mime_decode(m1, &parts[2], &out, &len) && len == 4 && !memcmp(out, "\x00\x01\x02\xff", 4)); free(out);
    CHECK(!mime_display_text(m1, n, &out)); if (strcmp(out, "Caff\xc3\xa8 e una riga lunga che continua."))   /* the CRLF before a boundary belongs to the boundary (RFC 2046 5.1.1) */ { fprintf(stderr, "[%s]\n", out); abort(); } free(out);
    static const char html[] = "Content-Type: text/html; charset=windows-1252\r\n\r\n<style>x{}</style><b>A</b>&lt;b&gt;<br>\x93q\x94&#233;";
    CHECK(!mime_display_text(html, sizeof(html) - 1, &out) && !strcmp(out, "A<b>\n\xe2\x80\x9cq\xe2\x80\x9d\xc3\xa9")); free(out);
    char list[3][160]; CHECK(mime_addresses("\"Doe, J\" <j@d.test>, k@d.test , bad", list, 3) == 2 && !strcmp(list[0], "j@d.test") && !strcmp(list[1], "k@d.test"));
    mime_display_name("\"Ann Devon\" <ann@x.test>", v, sizeof(v)); CHECK(!strcmp(v, "Ann Devon"));
    mime_reply_subject("Re: hi", "Re: ", v, sizeof(v)); CHECK(!strcmp(v, "Re: hi"));
    mime_reply_subject("hi", "Fw: ", v, sizeof(v)); CHECK(!strcmp(v, "Fw: hi"));
    CHECK(store_parse_date("Wed, 11 Nov 2026 18:30:00 +0100") == 1794418200);
    /* Composition round trip with a non-ASCII subject, a dot line and an attachment. */
    char attach[600]; snprintf(attach, sizeof(attach), "%s/note.txt", root);
    FILE *f = fopen(attach, "wb"); CHECK(f && fwrite("abc\x00\xff", 1, 5, f) == 5 && !fclose(f));
    struct mime_attachment a = {attach, "n\xc3\xb6te.txt"};
    struct mime_compose c = {.from = "Zo\xc3\xab <zoe@x.test>", .to = "ann@x.test", .bcc = "secret@x.test", .subject = "Perch\xc3\xa9 s\xc3\xac",
        .body = "Line one\n.dot line\nCaff\xc3\xa8 = ok\n", .attachments = &a, .attachment_count = 1, .date = 1794418200, .host = "x.test", .serial = 7, .keep_bcc = 1};
    char *built; size_t bn; CHECK(!mime_build(&c, &built, &bn));
    CHECK(!mime_header(built, bn, "Subject", v, sizeof(v)) && !strcmp(v, "Perch\xc3\xa9 s\xc3\xac"));
    CHECK(!mime_header(built, bn, "From", v, sizeof(v)) && !strcmp(v, "Zo\xc3\xab <zoe@x.test>"));
    CHECK(!mime_header_raw(built, bn, "Date", v, sizeof(v)) && !strcmp(v, "Wed, 11 Nov 2026 17:30:00 +0000"));
    CHECK(!mime_header_raw(built, bn, "Bcc", v, sizeof(v)));
    for (size_t i = 0; i + 1 < bn; i++) CHECK(built[i] != '\n' || (i && built[i - 1] == '\r'));
    k = mime_parts(built, bn, parts, MIME_PARTS); CHECK(k == 2 && parts[1].attachment && !strcmp(parts[1].name, "n\xc3\xb6te.txt"));
    CHECK(!mime_decode(built, &parts[0], &out, NULL)); if (strcmp(out, "Line one\n.dot line\nCaff\xc3\xa8 = ok\n")) { fprintf(stderr, "[%s]\n%s", out, built); abort(); } free(out);
    CHECK(!mime_decode(built, &parts[1], &out, &len) && len == 5 && !memcmp(out, "abc\x00\xff", 5)); free(out);
    bn = mime_strip_bcc(built, bn); CHECK(mime_header_raw(built, bn, "Bcc", v, sizeof(v)) == -ENOENT && !mime_header_raw(built, bn, "To", v, sizeof(v)));
    free(built);
    /* Rich Text (HTML): plain and HTML alternatives, inside multipart/mixed when there are attachments. */
    c.html = 1; c.keep_bcc = 0; c.body = "Tom & <Jerry>\n\n  two spaces\n";
    CHECK(!mime_build(&c, &built, &bn));
    CHECK(!mime_header_raw(built, bn, "Content-Type", v, sizeof(v)) && !strncmp(v, "multipart/mixed", 15) && strstr(built, "Content-Type: multipart/alternative;"));
    k = mime_parts(built, bn, parts, MIME_PARTS); CHECK(k == 3 && !strcmp(parts[0].type, "text/plain") && !strcmp(parts[1].type, "text/html") && parts[2].attachment);
    CHECK(!mime_decode(built, &parts[1], &out, NULL) && strstr(out, "<DIV>Tom &amp; &lt;Jerry&gt;</DIV>\n<DIV>&nbsp;</DIV>\n<DIV>&nbsp;&nbsp;two spaces</DIV>") && strstr(out, "charset=utf-8")); free(out);
    CHECK(!mime_display_text(built, bn, &out) && !strcmp(out, "Tom & <Jerry>\n\n  two spaces\n")); free(out);
    free(built);
    c.attachment_count = 0; CHECK(!mime_build(&c, &built, &bn));
    CHECK(!mime_header_raw(built, bn, "Content-Type", v, sizeof(v)) && !strncmp(v, "multipart/alternative", 21));
    k = mime_parts(built, bn, parts, MIME_PARTS); CHECK(k == 2 && !strcmp(parts[0].type, "text/plain") && !strcmp(parts[1].type, "text/html"));
    free(built); c.html = 0; c.attachment_count = 1; c.keep_bcc = 1;
    c.subject = "bad\r\nInjected: 1"; CHECK(mime_build(&c, &built, &bn) == -EINVAL);
    CHECK(!mime_quote("hello\n>older", "Ann", &out) && strstr(out, "From: Ann\n> hello\n>>older\n")); free(out);
    /* fx-mail round 3: RFC 3986 section 5.4 reference resolution (every normal and abnormal example). */
    static const char *const rfc3986[][2] = {{"g:h", "g:h"}, {"g", "http://a/b/c/g"}, {"./g", "http://a/b/c/g"}, {"g/", "http://a/b/c/g/"}, {"/g", "http://a/g"},
        {"//g", "http://g"}, {"?y", "http://a/b/c/d;p?y"}, {"g?y", "http://a/b/c/g?y"}, {"#s", "http://a/b/c/d;p?q#s"}, {"g#s", "http://a/b/c/g#s"},
        {"g?y#s", "http://a/b/c/g?y#s"}, {";x", "http://a/b/c/;x"}, {"g;x", "http://a/b/c/g;x"}, {"g;x?y#s", "http://a/b/c/g;x?y#s"}, {"", "http://a/b/c/d;p?q"},
        {".", "http://a/b/c/"}, {"./", "http://a/b/c/"}, {"..", "http://a/b/"}, {"../", "http://a/b/"}, {"../g", "http://a/b/g"}, {"../..", "http://a/"},
        {"../../", "http://a/"}, {"../../g", "http://a/g"}, {"../../../g", "http://a/g"}, {"../../../../g", "http://a/g"}, {"/./g", "http://a/g"},
        {"/../g", "http://a/g"}, {"g.", "http://a/b/c/g."}, {".g", "http://a/b/c/.g"}, {"g..", "http://a/b/c/g.."}, {"..g", "http://a/b/c/..g"},
        {"./../g", "http://a/b/g"}, {"./g/.", "http://a/b/c/g/"}, {"g/./h", "http://a/b/c/g/h"}, {"g/../h", "http://a/b/c/h"}, {"g;x=1/./y", "http://a/b/c/g;x=1/y"},
        {"g;x=1/../y", "http://a/b/c/y"}, {"g?y/./x", "http://a/b/c/g?y/./x"}, {"g?y/../x", "http://a/b/c/g?y/../x"}, {"g#s/./x", "http://a/b/c/g#s/./x"},
        {"g#s/../x", "http://a/b/c/g#s/../x"}, {"http:g", "http:g"}};
    for (unsigned i = 0; i < sizeof(rfc3986) / sizeof(rfc3986[0]); i++) {
        CHECK(!mime_resolve_uri("http://a/b/c/d;p?q", rfc3986[i][0], v, sizeof(v)));
        if (strcmp(v, rfc3986[i][1])) { fprintf(stderr, "%s -> %s\n", rfc3986[i][0], v); abort(); }
    }
    CHECK(mime_resolve_uri("no-scheme/x", "g", v, sizeof(v)) == -EINVAL && mime_resolve_uri("http://a/b", "c", v, 8) == -E2BIG);
    CHECK(!mime_resolve_uri(MIME_THISMESSAGE, "pics/../img/a.png", v, sizeof(v)) && !strcmp(v, "thismessage:/img/a.png"));
    CHECK(mime_same_uri("HTTP://Example.COM", "http://example.com/") && mime_same_uri("http://a/%7euser/x%2fy#f", "http://a/~user/x%2Fy") && !mime_same_uri("http://a/A", "http://a/a"));
    CHECK(mime_same_uri("thismessage:///ciuki-mail-1", "thismessage:/ciuki-mail-1") && !mime_same_uri("thismessage:/a", "thismessage:/b"));   /* NetSurf's spelling */
    /* RFC 2557: the multipart's absolute Content-Location is the base of its parts (section 5), a folded
     * location is rejoined (4.4.2), a cid: location never matches a URL (8.3), other URIs match after resolution (8.2). */
    static const char page[] = "From: a@x.test\r\nSubject: page\r\nMIME-Version: 1.0\r\n"
        "Content-Type: multipart/related; boundary=r; type=\"text/html\"\r\nContent-Location: http://www.example.test/news/\r\n\r\n"
        "--r\r\nContent-Type: text/html; charset=utf-8\r\nContent-Location: index.html\r\n\r\n<img src=\"img/logo.png\"><img src=\"http://cdn.test/a%7eb.gif\">\r\n"
        "--r\r\nContent-Type: image/png\r\nContent-Location: img/\r\n logo.png\r\nContent-Transfer-Encoding: base64\r\n\r\niVBORw0KGgo=\r\n"
        "--r\r\nContent-Type: image/gif\r\nContent-Location: http://cdn.test/a~b.gif\r\n\r\nGIF89a\r\n"
        "--r\r\nContent-Type: image/gif\r\nContent-Location: cid:c1\r\n\r\nGIF87a\r\n"
        "--r\r\nContent-Type: text/plain\r\n\r\nno location\r\n--r--\r\n";
    k = mime_parts(page, sizeof(page) - 1, parts, MIME_PARTS);
    CHECK(k == 5 && !strcmp(parts[0].location, "http://www.example.test/news/index.html") && !parts[0].inherited);
    CHECK(!strcmp(parts[1].location, "http://www.example.test/news/img/logo.png") && !strcmp(parts[2].location, "http://cdn.test/a~b.gif"));
    CHECK(!strcmp(parts[3].location, "cid:c1") && parts[4].inherited && !strcmp(parts[4].location, "http://www.example.test/news/"));
    /* Round 4 (lead decision D12): the message is shown at its thismessage: URI, never at its location;
     * the location is only the base of its references and the HTML part is not served under it. */
    char document[MIME_LOCATION_MAX], base[MIME_LOCATION_MAX], type[96]; mail_html_document(parts, k, 0, 9, document, sizeof(document));
    CHECK(!strcmp(document, "thismessage:/ciuki-mail-9"));
    mail_html_base(parts, k, 0, base, sizeof(base)); CHECK(!strcmp(base, "http://www.example.test/news/index.html"));
    CHECK(!mime_resolve_uri(base, "img/logo.png", v, sizeof(v)) && !strcmp(v, "http://www.example.test/news/img/logo.png"));
    CHECK(!mail_html_resource(page, sizeof(page) - 1, parts, k, document, document, &out, &len, type, sizeof(type)) && strstr(out, "img/logo.png") && !strcmp(type, "text/html; charset=utf-8")); free(out);
    CHECK(mail_html_resource(page, sizeof(page) - 1, parts, k, document, base, &out, &len, type, sizeof(type)) == -ENOENT);
    CHECK(mail_html_resource(page, sizeof(page) - 1, parts, k, document, "HTTP://www.example.test/news/./index.html", &out, &len, type, sizeof(type)) == -ENOENT);
    CHECK(!mail_html_resource(page, sizeof(page) - 1, parts, k, document, "http://www.example.test/news/img/logo.png", &out, &len, type, sizeof(type)) && len == 8 && !memcmp(out, "\x89PNG", 4) && !strcmp(type, "image/png")); free(out);
    CHECK(!mail_html_resource(page, sizeof(page) - 1, parts, k, document, "http://CDN.test/a%7Eb.gif", &out, &len, type, sizeof(type)) && !strncmp(out, "GIF89a", 6)); free(out);
    CHECK(mail_html_resource(page, sizeof(page) - 1, parts, k, document, "http://www.example.test/news/", &out, &len, type, sizeof(type)) == -ENOENT);
    CHECK(mail_html_resource(page, sizeof(page) - 1, parts, k, document, "cid:c1", &out, &len, type, sizeof(type)) == -ENOENT);
    CHECK(mail_html_resource(page, sizeof(page) - 1, parts, k, document, "http://www.example.test/news/img/other.png", &out, &len, type, sizeof(type)) == -ENOENT);
    /* No absolute base: relative locations resolve against thismessage:/ (section 5 (e)); the document gets a unique one. */
    static const char bare[] = "MIME-Version: 1.0\r\nContent-Type: multipart/related; boundary=q\r\n\r\n--q\r\nContent-Type: text/html\r\n\r\n<img src=\"pics/a.png\">\r\n"
        "--q\r\nContent-Type: image/png\r\nContent-Location: pics/a.png\r\n\r\nPNG!\r\n--q--\r\n";
    k = mime_parts(bare, sizeof(bare) - 1, parts, MIME_PARTS);
    CHECK(k == 2 && !parts[0].location[0] && !parts[0].inherited && !strcmp(parts[1].location, "thismessage:/pics/a.png"));
    mail_html_document(parts, k, 0, 3, document, sizeof(document)); CHECK(!strcmp(document, "thismessage:/ciuki-mail-3"));
    mail_html_base(parts, k, 0, base, sizeof(base)); CHECK(!base[0]);                       /* no location: the document URI is the base */
    CHECK(!mime_resolve_uri(document, "pics/a.png", v, sizeof(v)) && !strcmp(v, "thismessage:/pics/a.png"));
    CHECK(!mail_html_resource(bare, sizeof(bare) - 1, parts, k, document, v, &out, &len, type, sizeof(type)) && len == 4 && !memcmp(out, "PNG!", 4)); free(out);
    CHECK(!mail_html_resource(bare, sizeof(bare) - 1, parts, k, document, document, &out, &len, type, sizeof(type)) && strstr(out, "pics/a.png")); free(out);
    puts("PASS mime");
}

/* ---- charsets (fx-mail: libparserutils codecs; expected bytes from Python's codecs) ---- */
static void charset_is(const char *charset, const char *in, size_t n, const char *want)
{
    char out[128]; int e = mime_charset_utf8(charset, in, n, out, sizeof(out));
    if (e || strcmp(out, want)) { fprintf(stderr, "charset %s: %d [%s]\n", charset ? charset : "(none)", e, out); abort(); }
}
static void test_charsets(void)
{
    charset_is("iso-8859-2", "\xa3\xf3\x64\xbc", 4, "\xc5\x81\xc3\xb3\x64\xc5\xba");                 /* Łódź */
    charset_is("latin2", "\xa3\xf3\x64\xbc", 4, "\xc5\x81\xc3\xb3\x64\xc5\xba");                     /* IANA alias */
    charset_is("windows-1251", "\xcf\xf0\xe8\xe2\xe5\xf2", 6, "\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82");
    charset_is("ISO_8859-5", "\xbf\xe0\xd8", 3, "\xd0\x9f\xd1\x80\xd0\xb8");
    charset_is("iso-8859-7", "\xe1\xe2\xe3", 3, "\xce\xb1\xce\xb2\xce\xb3");
    charset_is("cp1253", "\xc1", 1, "\xce\x91");
    charset_is("cp1250", "\x8a", 1, "\xc5\xa0");
    charset_is("iso-8859-15", "\xa4", 1, "\xe2\x82\xac");
    /* WHATWG labels: iso-8859-1 and us-ascii are windows-1252, iso-8859-9 is windows-1254. */
    charset_is("iso-8859-1", "\x80\xe8", 2, "\xe2\x82\xac\xc3\xa8");
    charset_is("us-ascii", "\x80", 1, "\xe2\x82\xac");
    charset_is("iso-8859-9", "\x80\xfd", 2, "\xe2\x82\xac\xc4\xb1");
    /* UTF-16 with a byte-order mark and UTF-16LE. */
    charset_is("utf-16le", "h\0\xe8\0", 4, "h\xc3\xa8");
    charset_is("UTF-16BE", "\0h\0i", 4, "hi");
    charset_is("utf-16", "\xff\xfeh\0i\0", 6, "hi");                 /* RFC 2781: the mark gives the order */
    charset_is("utf-16", "\0h\xd8\x3d\xde\x00", 6, "h\xf0\x9f\x98\x80");   /* big-endian without a mark; a surrogate pair */
    /* UTF-8: kept when well formed (four-byte sequences included), windows-1252 when not. */
    charset_is("utf-8", "\xf0\x9f\x98\x80", 4, "\xf0\x9f\x98\x80");
    charset_is("utf-8", "Caff\xe8", 5, "Caff\xc3\xa8");
    charset_is(NULL, "Caff\xc3\xa8", 6, "Caff\xc3\xa8");
    charset_is("", "Caff\xe8", 5, "Caff\xc3\xa8");
    /* Unknown labels stay readable. */
    charset_is("x-unknown", "\xc3\xa9", 2, "\xc3\xa9");
    charset_is("x-unknown", "\xe9", 1, "\xc3\xa9");
    /* fx-mail round 2: KOI8 and CJK through the !Unicode tables (expected bytes from Python's codecs). */
    charset_is("KOI8-R", "abc\xe9", 4, "abc\xd0\x98");
    charset_is("koi8-u", "\xf5\xcb\xd2\xc1\xa7\xce\xc1", 7, "\xd0\xa3\xd0\xba\xd1\x80\xd0\xb0\xd1\x97\xd0\xbd\xd0\xb0");   /* RFC 2319 letters */
    charset_is("ISO-2022-JP", "\x1b\x24\x42\x46\x7c\x4b\x5c\x38\x6c\x24\x4e\x25\x61\x21\x3c\x25\x6b\x1b\x28\x42!", 21,
               "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\xe3\x81\xae\xe3\x83\xa1\xe3\x83\xbc\xe3\x83\xab!");
    charset_is("iso-2022-jp", "\x1b(J\\~\x1b(B\\", 9, "\xc2\xa5\xe2\x80\xbe\\");                            /* JIS X 0201 Roman */
    charset_is("Shift_JIS", "\x83\x65\x83\x58\x83\x67\xb1", 7, "\xe3\x83\x86\xe3\x82\xb9\xe3\x83\x88\xef\xbd\xb1");   /* + half-width katakana */
    charset_is("cp932", "\x87\x40\xfa\x40\xed\x40\xf0\x40", 8, "\xe2\x91\xa0\xe2\x85\xb0\xe7\xba\x8a\xee\x80\x80");   /* NEC, IBM, NEC-selected IBM, user area */
    charset_is("euc-jp", "\xb4\xc1\xbb\xfa\x8e\xb1", 6, "\xe6\xbc\xa2\xe5\xad\x97\xef\xbd\xb1");
    charset_is("gb2312", "\xd6\xd0\xce\xc4", 4, "\xe4\xb8\xad\xe6\x96\x87");
    charset_is("HZ-GB-2312", "a~{VPND~}~~b", 12, "a\xe4\xb8\xad\xe6\x96\x87~b");
    charset_is("gbk", "\x81\x40x", 3, "\xef\xbf\xbdx");                                                       /* GBK extension: one U+FFFD */
    charset_is("euc-kr", "\xc7\xd1\xb1\xb9\xbe\xee", 6, "\xed\x95\x9c\xea\xb5\xad\xec\x96\xb4");
    charset_is("ks_c_5601-1987", "\xc7\xd1\x81\x41.", 5, "\xed\x95\x9c\xef\xbf\xbd.");                         /* CP949 extension: one U+FFFD */
    charset_is("ISO-2022-KR", "\x1b\x24\x29\x43\x0e\x47\x51\x31\x39\x0f.", 11, "\xed\x95\x9c\xea\xb5\xad.");
    charset_is("big5", "\xa4\xa4\xa4\xe5", 4, "\xe4\xb8\xad\xe6\x96\x87");
    /* C1 controls of ISO-8859 are not text. */
    charset_is("iso-8859-2", "a\x85" "b", 3, "a\xef\xbf\xbd" "b");
    char small[4]; CHECK(mime_charset_utf8("windows-1251", "\xcf\xf0\xe8\xe2", 4, small, sizeof(small)) == -E2BIG && strlen(small) < 4);
    CHECK(mime_charset_utf8("utf-8", "abcd", 4, small, sizeof(small)) == -E2BIG);
    CHECK(mime_valid_utf8("\xc3\xa8", 2) && !mime_valid_utf8("\xc0\xaf", 2) && !mime_valid_utf8("\xed\xa0\x80", 3) && !mime_valid_utf8("\xf4\x90\x80\x80", 4) && !mime_valid_utf8("\xe2\x82", 2));
    /* Encoded words and bodies in a non-Latin-1 charset. */
    static const char m[] = "Subject: =?ISO-8859-2?Q?=A3=F3d=BC?= =?windows-1251?B?z/Do4uXy?=\r\nContent-Type: text/plain; charset=\"koi8-u\"\r\n\r\nx\r\n";
    char v[128]; CHECK(!mime_header(m, sizeof(m) - 1, "Subject", v, sizeof(v)) && !strcmp(v, "\xc5\x81\xc3\xb3\x64\xc5\xba\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82"));
    /* The usual Japanese encoded word (RFC 1468 text in an RFC 2047 B word) and a KOI8-R body. */
    static const char jp[] = "Subject: =?ISO-2022-JP?B?GyRCN29MPiVGJTklSBsoQg==?=\r\nContent-Type: text/plain; charset=koi8-r\r\n\r\n\xf0\xd2\xc9\xd7\xc5\xd4\r\n";
    CHECK(!mime_header(jp, sizeof(jp) - 1, "Subject", v, sizeof(v)) && !strcmp(v, "\xe4\xbb\xb6\xe5\x90\x8d\xe3\x83\x86\xe3\x82\xb9\xe3\x83\x88"));
    char *body = NULL; CHECK(!mime_display_text(jp, sizeof(jp) - 1, &body) && !strncmp(body, "\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82", 12)); free(body);
    /* Whole-table oracle: test_mail.py writes every code of each charset to <dir>/<label>.in and
     * compares <label>.out with Python's codecs (an independent implementation). */
    const char *oracle = getenv("MAIL_CHARSET_ORACLE");
    static const char *const labels[] = {"koi8-r", "koi8-u", "euc-jp", "shift_jis", "windows-31j", "iso-2022-jp", "gb2312", "hz-gb-2312", "euc-kr", "iso-2022-kr", "big5"};
    for (unsigned i = 0; oracle && i < sizeof(labels) / sizeof(labels[0]); i++) {
        char path[700]; snprintf(path, sizeof(path), "%s/%s.in", oracle, labels[i]);
        FILE *f = fopen(path, "rb"); CHECK(f); char *in = malloc(1 << 20); CHECK(in); size_t n = fread(in, 1, 1 << 20, f); fclose(f);
        char *out = malloc(n * 4 + 16); CHECK(out && !mime_charset_utf8(labels[i], in, n, out, n * 4 + 16));
        snprintf(path, sizeof(path), "%s/%s.out", oracle, labels[i]);
        f = fopen(path, "wb"); CHECK(f && fwrite(out, 1, strlen(out), f) == strlen(out)); fclose(f); free(in); free(out);
    }
    puts("PASS charsets");
}

/* ---- store ---- */
static struct mail_store store;
static void test_store(void)
{
    char dir[600]; snprintf(dir, sizeof(dir), "%s/mail", root);
    CHECK(!store_open(&store, dir));
    char f1[24], f2[24];
    CHECK(!store_add(&store, "Inbox", "Subject: old\r\nDate: Mon, 1 Jan 2024 00:00:00 +0000\r\n\r\nx\r\n", 52, 0, f1));
    CHECK(!store_add(&store, "Inbox", "Subject: new\r\nFrom: A <a@x>\r\nDate: Tue, 2 Jan 2024 00:00:00 +0000\r\n\r\ny\r\n", 69, MAIL_FLAG_READ, f2));
    CHECK(!strcmp(f1, "00000001.eml") && !strcmp(f2, "00000002.eml"));
    struct mail_summary *list; unsigned n;
    CHECK(!store_list(&store, "Inbox", &list, &n) && n == 2 && !strcmp(list[0].subject, "new") && !strcmp(list[0].from, "A") && list[0].flags == MAIL_FLAG_READ && !list[1].flags);
    free(list);
    CHECK(store_unread(&store, "Inbox") == 1);
    CHECK(!store_set_flags(&store, "Inbox", f1, MAIL_FLAG_READ | MAIL_FLAG_REPLIED) && store_flags(&store, "Inbox", f1) == (MAIL_FLAG_READ | MAIL_FLAG_REPLIED));
    CHECK(!store_move(&store, "Inbox", f1, "Deleted Items") && store_unread(&store, "Inbox") == 0);
    CHECK(!store_list(&store, "Deleted Items", &list, &n) && n == 1 && list[0].flags == (MAIL_FLAG_READ | MAIL_FLAG_REPLIED)); free(list);
    CHECK(!store_empty_deleted(&store) && !store_list(&store, "Deleted Items", &list, &n) && !n); free(list);
    CHECK(store_valid_folder("Inbox") && !store_valid_folder("../x") && !store_valid_folder("a/b") && store_valid_folder("News/srv/comp.os.misc") && !store_valid_folder("News/srv/bad name"));
    CHECK(!store_create_folder(&store, "Family") && store_create_folder(&store, "Family") == -EEXIST);
    char names[4][MAIL_FOLDER_NAME]; CHECK(store_folders(&store, names, 4) == 1 && !strcmp(names[0], "Family"));
    CHECK(store_delete_folder(&store, "Inbox") == -EPERM && !store_delete_folder(&store, "Family"));
    struct mail_account acc[2] = {{.id = "mail1", .name = "Posta", .kind = MAIL_ACCOUNT_MAIL, .server = "pop.test", .port = 110, .smtp = "smtp.test", .smtp_port = 25,
        .user = "owner", .display = "Owner", .email = "owner@x.test", .smtp_auth = 1},
        {.id = "news1", .name = "News", .kind = MAIL_ACCOUNT_NEWS, .server = "news.test", .port = 119, .user = "reader"}};
    CHECK(!store_accounts_save(&store, acc, 2));
    struct mail_account back[MAIL_ACCOUNTS]; CHECK(store_accounts_load(&store, back, MAIL_ACCOUNTS) == 2 && !memcmp(&back[0], &acc[0], sizeof(acc[0])) && !memcmp(&back[1], &acc[1], sizeof(acc[1])));
    /* fx-mail round 3 (D6): accounts.cfg version 3 keeps Secure Password Authentication; version 2 files read without it. */
    acc[0].spa = 1; CHECK(!store_accounts_save(&store, acc, 2) && store_accounts_load(&store, back, MAIL_ACCOUNTS) == 2 && back[0].spa == 1 && !back[1].spa);
    { char path[700]; snprintf(path, sizeof(path), "%s/accounts.cfg", dir); FILE *v2 = fopen(path, "w");
      CHECK(v2 && fputs("CiukiOS Mail Accounts 2\nmail1\t1\tPosta\tpop.test\t110\tsmtp.test\t25\towner\tOwner\towner@x.test\t\t0\t1\t0\t0\t0\t1\n", v2) >= 0 && !fclose(v2));
      CHECK(store_accounts_load(&store, back, MAIL_ACCOUNTS) == 1 && back[0].imap && !back[0].spa); }
    struct mail_account news_spa = acc[1]; news_spa.spa = 1; CHECK(!store_account_valid(&news_spa));
    acc[0].spa = 0; CHECK(!store_accounts_save(&store, acc, 2));
    struct mail_account bad = acc[0]; strcpy(bad.server, "a\tb"); CHECK(store_accounts_save(&store, &bad, 1) == -EINVAL);
    bad = acc[0]; strcpy(bad.id, "../x"); CHECK(!store_account_valid(&bad));
    CHECK(!store_uidl_seen(&store, "mail1", "u1") && !store_uidl_add(&store, "mail1", "u1") && store_uidl_seen(&store, "mail1", "u1") && store_uidl_add(&store, "mail1", "bad uid") == -EINVAL);
    CHECK(!store_subscribe(&store, "news1", "comp.os.misc", 1) && !store_subscribe(&store, "news1", "alt.test", 1) && !store_subscribe(&store, "news1", "alt.test", 1));
    char groups[4][128]; CHECK(store_subscribed(&store, "news1", groups, 4) == 2 && !strcmp(groups[0], "alt.test"));
    CHECK(!store_subscribe(&store, "news1", "alt.test", 0) && store_subscribed(&store, "news1", groups, 4) == 1);
    puts("PASS store");
}

/* ---- POP3 ---- */
static const char *pop_messages[] = {"Subject: one\r\n\r\n..leading dot\r\nbody\r\n", "Subject: two\r\n\r\nsecond\r\n"};
static void pop_script(struct peer *p)
{
    /* fx-mail round 2: option 4 the RFC 1939 section 7 APOP example (greeting
     * timestamp, mrose/tanstaaf), 5 CAPA with SASL CRAM-MD5 and the RFC 2195
     * example (tim/tanstaaftanstaaf), 6 a timestamp but every APOP refused. */
    char line[512]; peer_send(p, p->option == 4 || p->option == 6 ? "+OK POP3 server ready <1896.697170952@dbc.mtview.ca.us>\r\n" : "+OK POP3 ready\r\n");
    while (!peer_line(p, line, sizeof(line))) {
        if (!strcmp(line, "CAPA") && p->option == 5) peer_send(p, "+OK Capability list follows\r\nTOP\r\nUIDL\r\nSASL PLAIN CRAM-MD5\r\n.\r\n");
        else if (!strncmp(line, "APOP ", 5)) peer_send(p, p->option == 4 && !strcmp(line, "APOP mrose c4c9334bac560ecc979e58001b3e22fb") ? "+OK maildrop has 2 messages\r\n" : "-ERR [AUTH] permission denied\r\n");
        else if (!strcmp(line, "AUTH CRAM-MD5") && p->option == 5) {
            peer_send(p, "+ PDE4OTYuNjk3MTcwOTUyQHBvc3RvZmZpY2UucmVzdG9uLm1jaS5uZXQ+\r\n");
            if (peer_line(p, line, sizeof(line))) return;
            peer_send(p, strcmp(line, "dGltIGI5MTNhNjAyYzdlZGE3YTQ5NWI0ZTZlNzMzNGQzODkw") ? "-ERR [AUTH] authentication failed\r\n" : "+OK maildrop locked and ready\r\n");
        }
        else if (!strcmp(line, "STLS")) { if (p->option == 3) { peer_send(p, "+OK Begin TLS\r\n+OK injected\r\n"); continue; } peer_send(p, "+OK Begin TLS\r\n"); peer_tls(p); }
        else if (!strcmp(line, "USER owner")) peer_send(p, "+OK\r\n");
        else if (!strncmp(line, "PASS ", 5)) peer_send(p, strcmp(line + 5, "secret") ? "-ERR [AUTH] bad password\r\n" : "+OK logged in\r\n");
        else if (!strcmp(line, "UIDL")) peer_send(p, p->option == 1 ? "-ERR no UIDL\r\n" : "+OK\r\n1 uid-a\r\n2 uid-b\r\n.\r\n");
        else if (!strcmp(line, "LIST")) peer_send(p, "+OK\r\n1 40\r\n2 30\r\n.\r\n");
        else if (!strncmp(line, "RETR ", 5)) { int i = atoi(line + 5) - 1; peer_send(p, "+OK\r\n"); peer_send(p, pop_messages[i]); peer_send(p, ".\r\n"); }
        else if (!strncmp(line, "DELE ", 5)) peer_send(p, "+OK deleted\r\n");
        else if (!strcmp(line, "QUIT")) { peer_send(p, "+OK bye\r\n"); return; }
        else peer_send(p, "-ERR\r\n");
    }
}
static void test_pop3(void)
{
    struct mail_account a = {.id = "mail1", .name = "P", .kind = MAIL_ACCOUNT_MAIL, .server = "pop.test", .port = 110, .smtp = "smtp.test", .smtp_port = 25, .user = "owner", .email = "owner@x.test"};
    struct peer p; struct net_ctx ctx; struct mail_result r = {0};
    struct mail_net net = start_peer(&p, &ctx, "pop.test", 110, pop_script, 0);
    CHECK(!pop3_receive(&net, &store, &a, "secret", &r)); join_peer();
    CHECK(r.received == 2 && strstr(p.log, "DELE 1\nRETR 2\nDELE 2\nQUIT\n"));
    struct mail_summary *list; unsigned n; CHECK(!store_list(&store, "Inbox", &list, &n) && n == 3); free(list);
    char *m; size_t len; CHECK(!store_read(&store, "Inbox", "00000003.eml", &m, &len) && !strcmp(m, "Subject: one\r\n\r\n.leading dot\r\nbody\r\n")); free(m);
    /* Leave on server: the UIDLs already downloaded are skipped and nothing is deleted. */
    a.leave_on_server = 1; memset(&r, 0, sizeof(r));
    net = start_peer(&p, &ctx, "pop.test", 110, pop_script, 0);
    CHECK(!pop3_receive(&net, &store, &a, "secret", &r)); join_peer();
    CHECK(!r.received && r.skipped == 2 && !strstr(p.log, "RETR") && !strstr(p.log, "DELE"));
    /* A server without UIDL falls back to LIST and keeps the messages. */
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "pop.test", 110, pop_script, 1);
    CHECK(!pop3_receive(&net, &store, &a, "secret", &r)); join_peer();
    CHECK(r.received == 2 && strstr(p.log, "LIST\n") && !strstr(p.log, "DELE"));
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "pop.test", 110, pop_script, 0);
    CHECK(pop3_receive(&net, &store, &a, "wrong", &r) == -EPERM && strstr(net.error, "bad password")); join_peer();
    struct net_ctx refused = {-1, "pop.test", 110, 0}; net.ctx = &refused;
    CHECK(pop3_receive(&net, &store, &a, "secret", &r) == -ECONNREFUSED);
    /* fx-mail round 2: APOP with the RFC 1939 section 7 example; RFC 5034 AUTH CRAM-MD5 with the RFC 2195 example. */
    char stamp[64], digest[33];
    CHECK(pop3_apop_timestamp("+OK POP3 server ready <1896.697170952@dbc.mtview.ca.us>", stamp, sizeof(stamp)) && !strcmp(stamp, "<1896.697170952@dbc.mtview.ca.us>"));
    CHECK(!pop3_apop_timestamp("+OK ready <no-at-sign>", stamp, sizeof(stamp)) && !pop3_apop_timestamp("+OK ready", stamp, sizeof(stamp)) && !pop3_apop_timestamp("+OK <a@b c>", stamp, sizeof(stamp)));
    CHECK(!pop3_apop_digest("<1896.697170952@dbc.mtview.ca.us>", "tanstaaf", digest) && !strcmp(digest, "c4c9334bac560ecc979e58001b3e22fb"));
    struct mail_account apop = a; strcpy(apop.user, "mrose");
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "pop.test", 110, pop_script, 4);
    CHECK(!pop3_receive(&net, &store, &apop, "tanstaaf", &r) && r.skipped == 2); join_peer();
    CHECK(strstr(p.log, "CAPA\nAPOP mrose c4c9334bac560ecc979e58001b3e22fb\nUIDL\n") && !strstr(p.log, "PASS") && !strstr(p.log, "USER"));
    struct mail_account tim = a; strcpy(tim.user, "tim");
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "pop.test", 110, pop_script, 5);
    CHECK(!pop3_receive(&net, &store, &tim, "tanstaaftanstaaf", &r) && r.skipped == 2); join_peer();
    CHECK(strstr(p.log, "CAPA\nAUTH CRAM-MD5\ndGltIGI5MTNhNjAyYzdlZGE3YTQ5NWI0ZTZlNzMzNGQzODkw\nUIDL\n") && !strstr(p.log, "PASS") && !strstr(p.log, "APOP"));
    /* A refused secure mechanism falls back to USER/PASS; wrong credentials stay -EPERM. */
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "pop.test", 110, pop_script, 6);
    CHECK(!pop3_receive(&net, &store, &a, "secret", &r) && r.skipped == 2); join_peer();
    CHECK(strstr(p.log, "\nUSER owner\nPASS secret\nUIDL\n") && strstr(p.log, "CAPA\nAPOP owner "));
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "pop.test", 110, pop_script, 5);
    CHECK(pop3_receive(&net, &store, &tim, "wrong", &r) == -EPERM); join_peer();
    CHECK(strstr(p.log, "AUTH CRAM-MD5\n") && strstr(p.log, "USER tim\n"));
    /* fx-mail round 3 (D6): with Secure Password Authentication the password itself never goes out: APOP or
     * CRAM-MD5 only, a refusal is final, and a server offering neither is refused before any credential. */
    struct mail_account spa = apop; spa.spa = 1;
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "pop.test", 110, pop_script, 4);
    CHECK(!pop3_receive(&net, &store, &spa, "tanstaaf", &r)); join_peer(); CHECK(strstr(p.log, "APOP mrose ") && !strstr(p.log, "USER"));
    spa = a; spa.spa = 1;
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "pop.test", 110, pop_script, 6);
    CHECK(pop3_receive(&net, &store, &spa, "secret", &r) == -EPERM); join_peer(); CHECK(strstr(p.log, "APOP owner ") && !strstr(p.log, "USER") && !strstr(p.log, "PASS"));
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "pop.test", 110, pop_script, 0);
    CHECK(pop3_receive(&net, &store, &spa, "secret", &r) == -EOPNOTSUPP && strstr(net.error, "APOP")); join_peer(); CHECK(!strstr(p.log, "USER") && !strstr(p.log, "PASS"));
    puts("PASS pop3");
}

/* ---- SMTP ---- */
static void smtp_script(struct peer *p)
{
    char line[512]; peer_send(p, "220 smtp ready\r\n");
    while (!peer_line(p, line, sizeof(line))) {
        if (!strcmp(line, "EHLO ciukios") && p->option == 3) peer_send(p, "250-smtp.test\r\n250-AUTH LOGIN PLAIN CRAM-MD5\r\n250 8BITMIME\r\n");
        else if (!strcmp(line, "EHLO ciukios")) peer_send(p, !p->srv && p->option != 2 ? "250-smtp.test\r\n250-STARTTLS\r\n250-AUTH LOGIN PLAIN\r\n250 8BITMIME\r\n" : "250-smtp.test\r\n250-AUTH LOGIN PLAIN\r\n250 8BITMIME\r\n");
        else if (!strcmp(line, "AUTH CRAM-MD5")) {
            /* RFC 2195 section 2 example: challenge, user "tim", secret "tanstaaftanstaaf". */
            peer_send(p, "334 PDE4OTYuNjk3MTcwOTUyQHBvc3RvZmZpY2UucmVzdG9uLm1jaS5uZXQ+\r\n");
            if (peer_line(p, line, sizeof(line))) return;
            peer_send(p, strcmp(line, "dGltIGI5MTNhNjAyYzdlZGE3YTQ5NWI0ZTZlNzMzNGQzODkw") ? "535 no\r\n" : "235 ok\r\n");
        }
        else if (!strcmp(line, "STARTTLS")) { peer_send(p, "220 Ready to start TLS\r\n"); peer_tls(p); }
        else if (!strncmp(line, "AUTH PLAIN ", 11)) peer_send(p, strcmp(line + 11, "AG93bmVyAHNlY3JldA==") ? "535 no\r\n" : "235 ok\r\n");
        else if (!strncmp(line, "MAIL FROM:", 10) || !strncmp(line, "RCPT TO:", 8) || !strcmp(line, "RSET")) peer_send(p, "250 ok\r\n");
        else if (!strcmp(line, "DATA")) { peer_send(p, "354 go\r\n"); peer_data(p); if (p->option == 1) return; peer_send(p, "250 queued\r\n"); }
        else if (!strcmp(line, "QUIT")) { peer_send(p, "221 bye\r\n"); return; }
        else peer_send(p, "500 what\r\n");
    }
}
static void test_smtp(void)
{
    struct mail_account a = {.id = "mail1", .name = "P", .kind = MAIL_ACCOUNT_MAIL, .server = "pop.test", .port = 110, .smtp = "smtp.test", .smtp_port = 25,
        .user = "owner", .email = "owner@x.test", .smtp_auth = 1};
    struct mime_compose c = {.from = "Owner <owner@x.test>", .to = "Ann <ann@x.test>", .cc = "bob@x.test", .bcc = "carl@x.test", .subject = "Hi",
        .body = "Hello\n.\nend\n", .date = 1794418200, .serial = 1, .keep_bcc = 1};
    char *m; size_t n; CHECK(!mime_build(&c, &m, &n));
    char f[24]; CHECK(!store_add(&store, "Outbox", m, n, 0, f)); free(m);
    struct peer p; struct net_ctx ctx; struct mail_result r = {0};
    struct mail_net net = start_peer(&p, &ctx, "smtp.test", 25, smtp_script, 0);
    CHECK(!smtp_send_outbox(&net, &store, &a, "secret", &r)); join_peer();
    CHECK(r.sent == 1 && strstr(p.log, "MAIL FROM:<owner@x.test>\nRCPT TO:<ann@x.test>\nRCPT TO:<bob@x.test>\nRCPT TO:<carl@x.test>\nDATA\n"));
    CHECK(!strstr(p.data, "Bcc:") && !strstr(p.data, "carl@") && strstr(p.data, "\r\n..\r\nend\r\n") && strstr(p.data, "Subject: Hi\r\n"));
    struct mail_summary *list; unsigned count;
    CHECK(!store_list(&store, "Outbox", &list, &count) && !count); free(list);
    CHECK(!store_list(&store, "Sent Items", &list, &count) && count == 1); free(list);
    /* A lost final reply leaves the message flagged uncertain; it is never sent again automatically. */
    CHECK(!mime_build(&c, &m, &n) && !store_add(&store, "Outbox", m, n, 0, f)); free(m);
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "smtp.test", 25, smtp_script, 1);
    CHECK(smtp_send_outbox(&net, &store, &a, "secret", &r) == -ECONNRESET && r.uncertain == 1 && !r.sent); join_peer();
    CHECK(store_flags(&store, "Outbox", f) & MAIL_FLAG_UNCERTAIN);
    memset(&r, 0, sizeof(r)); struct net_ctx none = {-1, "smtp.test", 25, 0}; net.ctx = &none;
    CHECK(!smtp_send_outbox(&net, &store, &a, "secret", &r) && !none.connects && r.uncertain == 1);
    CHECK(!store_delete(&store, "Outbox", f));
    /* Wrong password. */
    CHECK(!mime_build(&c, &m, &n) && !store_add(&store, "Outbox", m, n, 0, f)); free(m);
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "smtp.test", 25, smtp_script, 0);
    CHECK(smtp_send_outbox(&net, &store, &a, "nope", &r) == -EPERM && !r.sent); join_peer();
    CHECK(!store_delete(&store, "Outbox", f));
    /* fx-mail: CRAM-MD5 (RFC 2195) is preferred in clear text; the peer checks the RFC's own example response. */
    CHECK(smtp_auth_choice("LOGIN PLAIN CRAM-MD5", 0) == 3 && smtp_auth_choice("LOGIN PLAIN CRAM-MD5", 1) == 1 && smtp_auth_choice("CRAM-MD5", 1) == 3);
    CHECK(smtp_auth_choice("LOGIN", 0) == 2 && !smtp_auth_choice("GSSAPI XOAUTH2", 0) && smtp_auth_choice("cram-md5\nPLAIN", 0) == 3 && !smtp_auth_choice("CRAM-MD5X PLAINX", 0));
    char cram[64]; CHECK(!smtp_cram_md5("tim", "tanstaaftanstaaf", "PDE4OTYuNjk3MTcwOTUyQHBvc3RvZmZpY2UucmVzdG9uLm1jaS5uZXQ+", cram, sizeof(cram)) && !strcmp(cram, "tim b913a602c7eda7a495b4e6e7334d3890"));
    CHECK(smtp_cram_md5("tim", "x", "AAAA", cram, 36) == -E2BIG);
    struct mail_account tim = a; strcpy(tim.user, "tim");
    CHECK(!mime_build(&c, &m, &n) && !store_add(&store, "Outbox", m, n, 0, f)); free(m);
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "smtp.test", 25, smtp_script, 3);
    CHECK(!smtp_send_outbox(&net, &store, &tim, "tanstaaftanstaaf", &r) && r.sent == 1 && strstr(p.log, "AUTH CRAM-MD5\n") && !strstr(p.log, "AUTH PLAIN")); join_peer();
    CHECK(!mime_build(&c, &m, &n) && !store_add(&store, "Outbox", m, n, 0, f)); free(m);
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "smtp.test", 25, smtp_script, 3);
    CHECK(smtp_send_outbox(&net, &store, &tim, "wrong", &r) == -EPERM && !r.sent); join_peer();
    /* fx-mail round 3 (D6): with SPA a refused CRAM-MD5 is final and a server without it is refused (no PLAIN or LOGIN). */
    struct mail_account spa = tim; spa.spa = 1;
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "smtp.test", 25, smtp_script, 3);
    CHECK(smtp_send_outbox(&net, &store, &spa, "wrong", &r) == -EPERM && !r.sent); join_peer(); CHECK(!strstr(p.log, "AUTH PLAIN") && !strstr(p.log, "AUTH LOGIN"));
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "smtp.test", 25, smtp_script, 2);
    CHECK(smtp_send_outbox(&net, &store, &spa, "tanstaaftanstaaf", &r) == -EOPNOTSUPP && !r.sent); join_peer(); CHECK(!strstr(p.log, "AUTH"));
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "smtp.test", 25, smtp_script, 3);
    CHECK(!smtp_send_outbox(&net, &store, &spa, "tanstaaftanstaaf", &r) && r.sent == 1); join_peer(); CHECK(strstr(p.log, "AUTH CRAM-MD5\n"));
    puts("PASS smtp");
}

/* ---- NNTP ---- */
static void nntp_script(struct peer *p)
{
    char line[512]; int authed = 0; peer_send(p, "200 news ready\r\n");
    while (!peer_line(p, line, sizeof(line))) {
        if (!strcmp(line, "STARTTLS")) { peer_send(p, "382 Continue with TLS negotiation\r\n"); peer_tls(p); }
        else if (!strcmp(line, "LIST")) peer_send(p, "215 groups\r\ncomp.os.misc 10 1 y\r\nalt.test 5 1 y\r\nit.comp.retrocomputing 3 1 y\r\n.\r\n");
        else if (!strcmp(line, "GROUP alt.test")) { if (p->option == 1 && !authed) peer_send(p, "480 auth required\r\n"); else peer_send(p, "211 3 3 5 alt.test\r\n"); }
        else if (!strcmp(line, "AUTHINFO USER reader")) peer_send(p, "381 pass\r\n");
        else if (!strcmp(line, "AUTHINFO PASS pw")) { authed = 1; peer_send(p, "281 ok\r\n"); }
        else if (!strncmp(line, "XOVER ", 6)) peer_send(p, "224 overview\r\n3\tFirst\tAnn <ann@x.test>\tMon, 1 Jan 2024 00:00:00 +0000\t<a3@x>\t\t100\t3\r\n"
                                                       "5\t=?UTF-8?Q?Caff=C3=A8?=\tBob <bob@x.test>\tTue, 2 Jan 2024 00:00:00 +0000\t<a5@x>\t<a3@x>\t90\t2\r\n.\r\n");
        else if (!strcmp(line, "ARTICLE 5")) peer_send(p, "220 5 <a5@x>\r\nFrom: Bob <bob@x.test>\r\nSubject: =?UTF-8?Q?Caff=C3=A8?=\r\nNewsgroups: alt.test\r\n\r\n..body\r\n.\r\n");
        else if (!strcmp(line, "POST")) { peer_send(p, "340 send\r\n"); peer_data(p); if (p->option == 2) return; peer_send(p, "240 posted\r\n"); }
        else if (!strcmp(line, "QUIT")) { peer_send(p, "205 bye\r\n"); return; }
        else peer_send(p, "500 what\r\n");
    }
}
static void test_nntp(void)
{
    struct mail_account a = {.id = "news1", .name = "N", .kind = MAIL_ACCOUNT_NEWS, .server = "news.test", .port = 119, .user = "reader"};
    struct peer p; struct net_ctx ctx; struct mail_result r = {0}; unsigned count;
    struct mail_net net = start_peer(&p, &ctx, "news.test", 119, nntp_script, 0);
    CHECK(!nntp_list_groups(&net, &store, &a, NULL, &count) && count == 3); join_peer();
    char names[4][128]; CHECK(nntp_cached_groups(&store, "news1", "COMP", names, 4) == 2 && !strcmp(names[0], "comp.os.misc"));
    net = start_peer(&p, &ctx, "news.test", 119, nntp_script, 1);
    CHECK(!nntp_headers(&net, &store, &a, "pw", "alt.test", 300, &r) && r.articles == 2); join_peer();
    CHECK(strstr(p.log, "GROUP alt.test\nAUTHINFO USER reader\nAUTHINFO PASS pw\nGROUP alt.test\nXOVER 3-5\n"));
    struct mail_summary *list; unsigned n;
    CHECK(!store_list(&store, "News/news1/alt.test", &list, &n) && n == 2 && list[0].number == 5 && !strcmp(list[0].subject, "Caff\xc3\xa8") && (list[0].flags & MAIL_FLAG_PARTIAL)); free(list);
    CHECK(!store_set_flags(&store, "News/news1/alt.test", "00000005.eml", MAIL_FLAG_PARTIAL | MAIL_FLAG_READ));
    net = start_peer(&p, &ctx, "news.test", 119, nntp_script, 0);
    CHECK(!nntp_article(&net, &store, &a, NULL, "alt.test", 5)); join_peer();
    CHECK(store_flags(&store, "News/news1/alt.test", "00000005.eml") == MAIL_FLAG_READ);
    char *m; size_t len; CHECK(!store_read(&store, "News/news1/alt.test", "00000005.eml", &m, &len) && strstr(m, "\r\n\r\n.body\r\n")); free(m);
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "news.test", 119, nntp_script, 0);
    CHECK(!nntp_headers(&net, &store, &a, NULL, "alt.test", 300, &r) && !r.articles); join_peer();
    struct mime_compose c = {.from = "Reader <r@x.test>", .newsgroups = "alt.test", .subject = "Post", .body = "text\n", .date = 1, .serial = 2};
    char *post; size_t pn; CHECK(!mime_build(&c, &post, &pn));
    net = start_peer(&p, &ctx, "news.test", 119, nntp_script, 0);
    CHECK(!nntp_post(&net, &a, NULL, post, pn) && strstr(p.data, "Newsgroups: alt.test\r\n")); join_peer();
    net = start_peer(&p, &ctx, "news.test", 119, nntp_script, 2);
    CHECK(nntp_post(&net, &a, NULL, post, pn) == -EINPROGRESS); join_peer();
    CHECK(nntp_post(&net, &a, NULL, "Subject: x\r\n\r\n", 14) == -EDESTADDRREQ);
    free(post);
    puts("PASS nntp");
}

/* ---- Windows Address Book ---- */
struct wb { unsigned char d[8192]; size_t n; };
static void w32(struct wb *b, uint32_t v) { for (int i = 0; i < 4; i++) b->d[b->n++] = (unsigned char)(v >> (8 * i)); }
static void wbytes(struct wb *b, const void *p, size_t n) { memcpy(b->d + b->n, p, n); b->n += n; }
static uint32_t le32_at(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static size_t utf16le(const char *ascii_or_latin, unsigned char *out)
{ size_t n = 0; for (const unsigned char *p = (const void *)ascii_or_latin; *p; p++) { out[n++] = *p; out[n++] = 0; } out[n++] = 0; out[n++] = 0; return n; }
/* An authored record: header, tag list and property heap as libwab documents the layout. */
static size_t wab_record_bytes(struct wb *b, uint32_t live, uint32_t id, int distlist, int eight_bit)
{
    size_t start = b->n; struct wb heap = {0}; uint32_t tags[8]; unsigned k = 0; unsigned char u[256];
    #define STRPROP(tag, s) do { tags[k++] = (tag); w32(&heap, (tag)); if (((tag) & 0xffff) == 0x1f) { size_t l = utf16le(s, u); w32(&heap, (uint32_t)l); wbytes(&heap, u, l); } \
        else { w32(&heap, (uint32_t)strlen(s) + 1); wbytes(&heap, s, strlen(s) + 1); } } while (0)
    tags[k++] = 0x0ffe0003; w32(&heap, 0x0ffe0003); w32(&heap, 4); w32(&heap, distlist ? 8 : 6);
    if (eight_bit) { STRPROP(0x3001001e, "Ren\xe9 Ch\xe8vre"); STRPROP(0x3003001e, "rene@x.test"); STRPROP(0x3a08001e, "+33 1 555"); }
    else {
        STRPROP(0x3001001f, "Ann Devon"); STRPROP(0x3a06001f, "Ann"); STRPROP(0x3a11001f, "Devon"); STRPROP(0x3a1c001f, "+1 555 0199");
        tags[k++] = 0x3a56101f; w32(&heap, 0x3a56101f); w32(&heap, 2);
        unsigned char e1[64], e2[64]; size_t l1 = utf16le("ann@x.test", e1), l2 = utf16le("ann.devon@work.test", e2);
        w32(&heap, (uint32_t)(8 + l1 + l2)); w32(&heap, (uint32_t)l1); wbytes(&heap, e1, l1); w32(&heap, (uint32_t)l2); wbytes(&heap, e2, l2);
    }
    #undef STRPROP
    w32(b, live); w32(b, 1); w32(b, id); w32(b, k); w32(b, 0x20); w32(b, 0); w32(b, 0); w32(b, (uint32_t)heap.n);
    for (unsigned i = 0; i < k; i++) w32(b, tags[i]);
    wbytes(b, heap.d, heap.n);
    return start;
}
static unsigned added_count; static struct wab_contact added_list[8];
/* fx-gap61 round 4: the binary writer. */
struct got { unsigned contacts, lists; uint32_t id[8]; struct wab_contact c[8]; struct wab_list *l; uint32_t list_id; };
static int got_contact(void *ctx, uint32_t id, const struct wab_contact *w) { struct got *g = ctx; if (g->contacts < 8) { g->id[g->contacts] = id; g->c[g->contacts] = *w; } g->contacts++; return 0; }
static int got_list(void *ctx, uint32_t id, const struct wab_list *l) { struct got *g = ctx; if (!g->lists++) { *g->l = *l; g->list_id = id; } return 0; }
static void read_got(const unsigned char *d, size_t n, struct got *g)
{
    static struct wab_list one; memset(g, 0, sizeof(*g)); g->l = &one; memset(&one, 0, sizeof(one));
    struct wab_binary_sink sink = {g, got_contact, got_list}; unsigned skipped = 0;
    CHECK(wab_read_binary_records(d, n, &sink, &skipped) >= 0);
}
static int has_bytes(const unsigned char *d, size_t n, const void *what, size_t k) { for (size_t i = 0; i + k <= n; i++) if (!memcmp(d + i, what, k)) return 1; return 0; }
static void test_wab_write(const struct wb *base, size_t r1, size_t r4)
{
    static struct wb o; memset(&o, 0, sizeof(o));
    memcpy(o.d, base->d, 24 + 6 * 16); o.n = 24 + 6 * 16;
    /* r1 (Ann Devon) and r4 (8-bit Rene) copied, then a record with a property the format does not model (PR_USER_CERTIFICATE). */
    size_t a1 = o.n; { size_t n1 = 32 + 4 * (base->d[r1 + 12]) + (base->d[r1 + 28] | base->d[r1 + 29] << 8); wbytes(&o, base->d + r1, n1); }
    size_t a4 = o.n; { size_t n4 = 32 + 4 * (base->d[r4 + 12]) + (base->d[r4 + 28] | base->d[r4 + 29] << 8); wbytes(&o, base->d + r4, n4); }
    o.d[a4 + 8] = 4;
    size_t a5 = o.n; { struct wb heap = {0}; unsigned char u[64]; size_t l = utf16le("Cert Person", u);
        w32(&heap, 0x0ffe0003); w32(&heap, 4); w32(&heap, 6); w32(&heap, 0x3001001f); w32(&heap, (uint32_t)l); wbytes(&heap, u, l);
        w32(&heap, 0x3a220102); w32(&heap, 4); wbytes(&heap, "CERT", 4);
        w32(&o, 1); w32(&o, 1); w32(&o, 5); w32(&o, 3); w32(&o, 0x20); w32(&o, 0); w32(&o, 0); w32(&o, (uint32_t)heap.n);
        w32(&o, 0x0ffe0003); w32(&o, 0x3001001f); w32(&o, 0x3a220102); wbytes(&o, heap.d, heap.n); }
    size_t index = o.n; w32(&o, 1); w32(&o, (uint32_t)a1); w32(&o, 4); w32(&o, (uint32_t)a4); w32(&o, 5); w32(&o, (uint32_t)a5);
    size_t text = o.n; const char *names[3] = {"Ann Devon", "Ren\xe9 Ch\xe8vre", "Cert Person"}; uint32_t ids[3] = {1, 4, 5};
    for (int i = 0; i < 3; i++) { unsigned char e[0x40] = {0}; utf16le(names[i], e); wbytes(&o, e, 0x40); w32(&o, ids[i]); }
    unsigned char *desc = o.d + 24; memset(desc, 0, 6 * 16);
    struct wb t = {0}; w32(&t, 4000); w32(&t, 8); w32(&t, (uint32_t)index); w32(&t, 3); w32(&t, 34000); w32(&t, 0x44); w32(&t, (uint32_t)text); w32(&t, 3);
    memcpy(desc, t.d, 32);
    o.d[16] = 3; o.d[20] = 6;              /* the undocumented dwords: the live count, and one above the ids */
    struct got g; read_got(o.d, o.n, &g);
    CHECK(g.contacts == 3 && g.id[0] == 1 && g.id[1] == 4 && g.id[2] == 5 && !strcmp(g.c[1].display, "Ren\xc3\xa9 Ch\xc3\xa8vre"));
    /* 1 unchanged, 4 renamed, 5 given a title, a new list 9 with a contact and a bare address */
    struct wab_contact c4 = g.c[1], c5 = g.c[2]; strcpy(c4.display, "Ren\xc3\xa9 Ch\xc3\xa8vre-Dupont"); strcpy(c5.field[WAB_TITLE], "Signer");
    static struct wab_list team; memset(&team, 0, sizeof(team)); strcpy(team.name, "Team"); team.count = 2;
    strcpy(team.member[0], "Ann Devon <ann@x.test>"); strcpy(team.member[1], "solo@x.test");
    struct wab_binary_object obj[4] = {{1, &g.c[0], 0}, {4, &c4, 0}, {5, &c5, 0}, {9, 0, &team}};
    unsigned char *out = 0; size_t n = 0;
    CHECK(!wab_write_binary(o.d, o.n, obj, 4, &out, &n) && out);
    { size_t n1 = a4 - a1; CHECK(has_bytes(out, n, o.d + a1, n1)); }                       /* unchanged: byte for byte */
    { unsigned char cert[12]; memcpy(cert, "\x02\x01\x22\x3a\x04\x00\x00\x00" "CERT", 12); CHECK(has_bytes(out, n, cert, 12)); }   /* kept on a changed record */
    struct got back; read_got(out, n, &back);
    CHECK(back.contacts == 3 && back.lists == 1 && back.list_id == 9 && !strcmp(back.c[1].display, c4.display) && !strcmp(back.c[2].field[WAB_TITLE], "Signer"));
    CHECK(!strcmp(back.c[0].field[WAB_EMAILS], "ann.devon@work.test") && back.l->count == 2 && !strcmp(back.l->member[0], "Ann Devon <ann@x.test>") && !strcmp(back.l->member[1], "solo@x.test"));
    CHECK(out[16] == 4 && out[20] == 10);                                                   /* header dwords followed */
    /* the text index (display names, by its old entries) holds the new names, the list's too */
    CHECK(le32_at(out + 24) == 4000 && le32_at(out + 24 + 12) == 4 && le32_at(out + 40) == 34000 && le32_at(out + 40 + 4) == 0x44 && le32_at(out + 40 + 12) == 4);
    { unsigned char e[0x40] = {0}; utf16le("Team", e); CHECK(has_bytes(out, n, e, 0x40)); }
    for (unsigned t2 = 2; t2 < 6; t2++) CHECK(!le32_at(out + 24 + 16 * t2) && !le32_at(out + 24 + 16 * t2 + 12));
    free(out);
    /* a new file: the index and five text indexes */
    CHECK(!wab_write_binary(NULL, 0, obj, 4, &out, &n));
    CHECK(le32_at(out + 24) == 4000 && le32_at(out + 40) == 34000 && le32_at(out + 24 + 5 * 16) == 34000 && le32_at(out + 16) == 4 && le32_at(out + 20) == 10);
    read_got(out, n, &back); CHECK(back.contacts == 3 && back.lists == 1);
    free(out);
    /* refused: a repeated id, an object that is neither or both */
    struct wab_binary_object twice[2] = {{1, &g.c[0], 0}, {1, &c4, 0}}, both = {2, &c4, &team}, none = {3, 0, 0};
    CHECK(wab_write_binary(NULL, 0, twice, 2, &out, &n) == -EINVAL && wab_write_binary(NULL, 0, &both, 1, &out, &n) == -EINVAL && wab_write_binary(NULL, 0, &none, 1, &out, &n) == -EINVAL);
    puts("PASS wab binary writer (unchanged records byte for byte, unmodelled properties kept, lists, text index rebuilt, new file)");
}
static int add_one(void *ctx, const struct wab_contact *w) { (void)ctx; if (added_count < 8) added_list[added_count] = *w; added_count++; return 0; }
static void test_wab(void)
{
    static const unsigned char sig[16] = {0x9c, 0xcb, 0xcb, 0x8d, 0x13, 0x75, 0xd2, 0x11, 0x91, 0x58, 0x00, 0xc0, 0x4f, 0x79, 0x56, 0xa4};
    static struct wb b; memset(&b, 0, sizeof(b));
    wbytes(&b, sig, 16); w32(&b, 4); w32(&b, 4);
    size_t tables = b.n; for (int i = 0; i < 6 * 4; i++) w32(&b, 0);
    size_t r1 = wab_record_bytes(&b, 1, 1, 0, 0), r2 = wab_record_bytes(&b, 0, 2, 0, 0), r3 = wab_record_bytes(&b, 1, 3, 1, 0), r4 = wab_record_bytes(&b, 1, 4, 0, 1);
    size_t index = b.n; size_t at[4] = {r1, r2, r3, r4};
    for (int i = 0; i < 4; i++) { w32(&b, (uint32_t)i + 1); w32(&b, (uint32_t)at[i]); }
    struct wb t = {0}; w32(&t, 4000); w32(&t, 8); w32(&t, (uint32_t)index); w32(&t, 4); memcpy(b.d + tables, t.d, 16);
    unsigned skipped = 0; added_count = 0;
    CHECK(wab_read_binary(b.d, b.n, add_one, NULL, &skipped) == 2 && skipped == 2);
    CHECK(!strcmp(added_list[0].display, "Ann Devon") && !strcmp(added_list[0].email, "ann@x.test") && !strcmp(added_list[0].field[WAB_EMAILS], "ann.devon@work.test"));
    CHECK(!strcmp(added_list[0].field[WAB_MOBILE], "+1 555 0199") && !strcmp(added_list[0].field[WAB_LAST], "Devon"));
    CHECK(!strcmp(added_list[1].display, "Ren\xc3\xa9 Ch\xc3\xa8vre") && !strcmp(added_list[1].field[WAB_BUSINESS_PHONE], "+33 1 555"));
    /* Corruption: a heap length past the record is refused for that record only; a bad signature refuses the file. */
    struct wb bad = b; bad.d[r1 + 28] = 0xff; bad.d[r1 + 29] = 0xff; added_count = skipped = 0;
    CHECK(wab_read_binary(bad.d, bad.n, add_one, NULL, &skipped) == 1 && skipped == 3);
    bad = b; bad.d[0] ^= 1; CHECK(wab_read_binary(bad.d, bad.n, add_one, NULL, &skipped) == -EINVAL);
    CHECK(wab_read_binary(b.d, 40, add_one, NULL, &skipped) == -EINVAL);
    /* vCard 2.1 with a quoted-printable soft break and 3.0 escapes. */
    static const char vcf[] = "BEGIN:VCARD\r\nVERSION:2.1\r\nN:Rossi;Mario\r\nFN:Mario Rossi\r\nORG:Ciuki SpA;R&D\r\nTEL;WORK;VOICE:06 555\r\nTEL;CELL:333 1\r\n"
        "EMAIL;PREF;INTERNET:mario@x.test\r\nEMAIL;INTERNET:m2@x.test\r\nADR;HOME:;;Via Roma 1;Roma;RM;00100;Italia\r\n"
        "NOTE;CHARSET=ISO-8859-1;ENCODING=QUOTED-PRINTABLE:Caff=E8 e=\r\n biscotti=0D=0Aseconda riga\r\nEND:VCARD\r\n"
        "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Doe\\, Jane\r\nN:Doe;Jane;;;\r\nEMAIL;TYPE=INTERNET,PREF:jane@x.test\r\nNOTE:line1\\nline\r\n 2\r\nEND:VCARD\r\n";
    added_count = 0; CHECK(wab_read_vcard(vcf, sizeof(vcf) - 1, add_one, NULL) == 2);
    CHECK(!strcmp(added_list[0].display, "Mario Rossi") && !strcmp(added_list[0].field[WAB_FIRST], "Mario") && !strcmp(added_list[0].field[WAB_DEPARTMENT], "R&D"));
    CHECK(!strcmp(added_list[0].field[WAB_HOME_CITY], "Roma") && !strcmp(added_list[0].field[WAB_HOME_COUNTRY], "Italia") && !strcmp(added_list[0].field[WAB_MOBILE], "333 1"));
    CHECK(!strcmp(added_list[0].field[WAB_NOTES], "Caff\xc3\xa8 biscotti\r\nseconda riga") || !strcmp(added_list[0].field[WAB_NOTES], "Caff\xc3\xa8 e biscotti\r\nseconda riga"));
    CHECK(!strcmp(added_list[0].email, "mario@x.test") && !strcmp(added_list[0].field[WAB_EMAILS], "m2@x.test"));
    CHECK(!strcmp(added_list[1].display, "Doe, Jane") && !strcmp(added_list[1].field[WAB_NOTES], "line1\nline2"));
    static const char ldif[] = "version: 1\r\n\r\ndn: cn=Ann,mail=ann@x.test\r\ncn: Ann\r\nmail: ann@x.test\r\ndescription:: Q2FmZsOo\r\ntelephoneNumber: 1\r\n 23\r\n\r\n"
        "dn: cn=Bob\r\ncn: Bob\r\nmail: bob@x.test\r\n";
    added_count = 0; CHECK(wab_read_ldif(ldif, sizeof(ldif) - 1, add_one, NULL) == 2);
    CHECK(!strcmp(added_list[0].field[WAB_NOTES], "Caff\xc3\xa8") && !strcmp(added_list[0].field[WAB_BUSINESS_PHONE], "123") && !strcmp(added_list[1].email, "bob@x.test"));
    static const char csv[] = "Name,E-mail Address,Notes,Unknown\r\n\"Doe, Jane\",jane@x.test,\"say \"\"hi\"\"\",x\r\n,,,\r\nSolo,,,\r\n";
    added_count = 0; CHECK(wab_read_csv(csv, sizeof(csv) - 1, add_one, NULL) == 2 && !strcmp(added_list[0].display, "Doe, Jane") && !strcmp(added_list[0].field[WAB_NOTES], "say \"hi\""));
    CHECK(wab_read_csv("A,B\r\n1,2\r\n", 10, add_one, NULL) == -EINVAL);
    /* people_contact round trip keeps every field, with notes on several lines. */
    struct people_contact pc; struct wab_contact w = added_list[0], w2;
    strcpy(w.field[WAB_NOTES], "two\nlines \\ slash"); strcpy(w.field[WAB_HOME_CITY], "Roma");
    CHECK(!wab_to_people(&w, &pc) && !strchr(pc.extra, '\n') && !strcmp(pc.name, "Doe, Jane")); wab_from_people(&pc, &w2);
    CHECK(!strcmp(w2.field[WAB_NOTES], "two\nlines \\ slash") && !strcmp(w2.field[WAB_HOME_CITY], "Roma") && !strcmp(w2.email, w.email));
    /* fx-gap61 round 3: a named property stored by wab32.dll survives an edit in the native Address Book. */
    strcat(pc.extra, "\tx8001=Ciuki\\nrocks\tl8002=42"); wab_from_people(&pc, &w2);
    CHECK(!strcmp(w2.other, "x8001=Ciuki\\nrocks\tl8002=42"));
    strcpy(w2.field[WAB_TITLE], "Editor"); CHECK(!wab_to_people(&w2, &pc) && strstr(pc.extra, "title=Editor") && strstr(pc.extra, "\tx8001=Ciuki\\nrocks\tl8002=42"));
    /* Import into the shared address book (Find People's store), duplicates skipped, then export and import again. */
    char book_dir[600], path[700]; snprintf(book_dir, sizeof(book_dir), "%s/book", root); CHECK(!mkdir(book_dir, 0700));
    snprintf(path, sizeof(path), "%s/old.wab", root); FILE *f = fopen(path, "wb"); CHECK(f && fwrite(b.d, 1, b.n, f) == b.n && !fclose(f));
    /* fx-gap61 round 4: the distribution list record (r3, no members) arrives as a group */
    CHECK(wab_import_file(book_dir, path, &skipped) == 3 && skipped == 1);
    CHECK(!wab_import_file(book_dir, path, &skipped) && skipped == 4);
    { struct wab_group *g = calloc(WAB_GROUPS, sizeof(*g)); CHECK(g && wab_groups_load(book_dir, g, WAB_GROUPS) == 1 && !strcmp(g[0].name, "Ann Devon") && !g[0].count && g[0].id == 1); free(g); }
    snprintf(path, sizeof(path), "%s/cards.vcf", root); f = fopen(path, "wb"); CHECK(f && fwrite(vcf, 1, sizeof(vcf) - 1, f) == sizeof(vcf) - 1 && !fclose(f));
    CHECK(wab_import_file(book_dir, path, &skipped) == 2);
    struct people_book *book = malloc(sizeof(*book)); CHECK(book && !people_load(book_dir, book) && book->count == 4);
    CHECK(!strcmp(book->contact[0].phone, "+1 555 0199") && strstr(book->contact[0].extra, "emails=ann.devon@work.test"));
    char resolved[512]; CHECK(!wab_resolve(book, "ann, mario@x.test", resolved, sizeof(resolved)) && !strcmp(resolved, "Ann Devon <ann@x.test>, mario@x.test"));
    CHECK(wab_resolve(book, "nobody", resolved, sizeof(resolved)) == -ENOENT);
    char done[4][256]; CHECK(wab_complete(book, "ro", done, 4) == 1 && !strcmp(done[0], "Mario Rossi <mario@x.test>"));
    for (int format = 0; format < 3; format++) {
        char out[700], other[600]; snprintf(out, sizeof(out), "%s/export%d", root, format); snprintf(other, sizeof(other), "%s/book%d", root, format);
        CHECK(!wab_export_file(book_dir, out, format) && wab_export_file(book_dir, out, format) == -EEXIST && !mkdir(other, 0700));
        CHECK(wab_import_file(other, out, &skipped) == 4);
        struct people_book *again = malloc(sizeof(*again)); CHECK(again && !people_load(other, again) && again->count == 4);
        for (unsigned i = 0; i < 4; i++) {
            struct wab_contact x, y; wab_from_people(&book->contact[i], &x); wab_from_people(&again->contact[i], &y);
            if (memcmp(&x, &y, sizeof(x))) { fprintf(stderr, "format %d contact %u differs: [%s] [%s]\n", format, i, book->contact[i].extra, again->contact[i].extra); abort(); }
        }
        free(again);
    }
    free(book);
    test_wab_write(&b, r1, r4);
    puts("PASS wab");
}

/* ---- LDAP ---- */
static size_t ber_put(unsigned char *o, unsigned char tag, const void *v, size_t n) { o[0] = tag; o[1] = (unsigned char)n; memcpy(o + 2, v, n); return n + 2; }
static size_t ldap_entry(unsigned char *o, const char *cn, const char *mail, const char *phone)
{
    unsigned char attrs[400]; size_t a = 0; const char *names[3] = {"cn", "mail", "telephoneNumber"}, *values[3] = {cn, mail, phone};
    for (int i = 0; i < 3; i++) {
        unsigned char part[150], set[120]; size_t s = ber_put(set, 0x04, values[i], strlen(values[i])), q = ber_put(part, 0x04, names[i], strlen(names[i]));
        q += ber_put(part + q, 0x31, set, s); a += ber_put(attrs + a, 0x30, part, q);
    }
    unsigned char op[500]; size_t k = ber_put(op, 0x04, "cn=x", 4); k += ber_put(op + k, 0x30, attrs, a);
    unsigned char msg[600]; size_t m = ber_put(msg, 0x02, "\x02", 1); m += ber_put(msg + m, 0x64, op, k);
    return ber_put(o, 0x30, msg, m);
}
static void ldap_script(struct peer *p)
{
    unsigned char in[4096]; ssize_t r = recv(p->fd, in, sizeof(in), 0);
    static const unsigned char bind[] = {0x30, 0x1a, 0x02, 0x01, 0x01, 0x60, 0x15, 0x02, 0x01, 0x03, 0x04, 0x08, 'c', 'n', '=', 'a', 'd', 'm', 'i', 'n', 0x80, 0x06, 's', 'e', 'c', 'r', 'e', 't'};
    CHECK(r == sizeof(bind) && !memcmp(in, bind, sizeof(bind)));
    static const unsigned char ok[] = {0x30, 0x0c, 0x02, 0x01, 0x01, 0x61, 0x07, 0x0a, 0x01, 0x00, 0x04, 0x00, 0x04, 0x00};
    CHECK(send(p->fd, ok, sizeof(ok), 0) == sizeof(ok));
    r = recv(p->fd, in, sizeof(in), 0); CHECK(r > 0 && (size_t)r < sizeof(in));
    memcpy(p->data, in, (size_t)r); p->data_used = (size_t)r;
    unsigned char out[2048]; size_t n = ldap_entry(out, "Ann Devon", "ann@x.test", "555 0101");
    n += ldap_entry(out + n, "Annette", "annette@x.test", "555 0102");
    static const unsigned char done[] = {0x30, 0x0c, 0x02, 0x01, 0x02, 0x65, 0x07, 0x0a, 0x01, 0x00, 0x04, 0x00, 0x04, 0x00};
    memcpy(out + n, done, sizeof(done)); n += sizeof(done);
    CHECK(send(p->fd, out, n, 0) == (ssize_t)n);
    recv(p->fd, in, sizeof(in), 0);
}
static void test_ldap(void)
{
    struct ldap_directory d = {.name = "Directory", .server = "ldap.test", .base = "o=ciuki", .user = "cn=admin", .port = 389, .timeout_s = 5, .max_results = 50};
    struct peer p; struct net_ctx ctx; struct wab_contact *found = calloc(8, sizeof(*found)); unsigned count;
    struct mail_net net = start_peer(&p, &ctx, "ldap.test", 389, ldap_script, 0);
    CHECK(!ldap_search(&net, &d, "secret", "ann", found, 8, &count)); join_peer();
    unsigned char expect[1024]; int n = ldap_encode_search(2, &d, "ann", expect, sizeof(expect));
    CHECK(n > 0 && (size_t)n == p.data_used && !memcmp(expect, p.data, (size_t)n));
    CHECK(count == 2 && !strcmp(found[0].display, "Ann Devon") && !strcmp(found[0].email, "ann@x.test") && !strcmp(found[0].field[WAB_BUSINESS_PHONE], "555 0101"));
    CHECK(ldap_search(&net, &d, "", "a*)(x", found, 8, &count) == -EINVAL);
    char dir[600]; snprintf(dir, sizeof(dir), "%s/book", root);
    struct ldap_directory list[LDAP_DIRECTORIES]; CHECK(!ldap_directories_save(dir, &d, 1) && ldap_directories_load(dir, list, LDAP_DIRECTORIES) == 1 && !memcmp(&list[0], &d, sizeof(d)));
    struct ldap_directory bad = d; strcpy(bad.server, "a b"); CHECK(ldap_directories_save(dir, &bad, 1) == -EINVAL);
    free(found);
    puts("PASS ldap");
}


/* ---- TLS (NW-9): POP3S, SMTPS, NNTPS, STLS and STARTTLS over the browser's port ---- */
static unsigned char *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb"); CHECK(f); unsigned char *d = malloc(65536); CHECK(d);
    *n = fread(d, 1, 65536, f); CHECK(*n && *n < 65536); fclose(f); return d;
}
static unsigned char *loaded[5];
static void load_server(int k, const char *cert, const char *key)
{
    size_t n; loaded[2 * k] = slurp(cert, &n); server_chain[k] = (br_x509_certificate){loaded[2 * k], n};
    size_t kn; loaded[2 * k + 1] = slurp(key, &kn);
    br_skey_decoder_init(&server_key[k]); br_skey_decoder_push(&server_key[k], loaded[2 * k + 1], kn);
    CHECK(!br_skey_decoder_last_error(&server_key[k]) && br_skey_decoder_key_type(&server_key[k]) == BR_KEYTYPE_EC);
}
/* The fixture CA becomes a personal Trusted Root of the shared store
 * (<sha256>.cer, as Internet Properties installs it). */
static void trust_ca(const char *ca)
{
    size_t n; unsigned char *der = slurp(ca, &n), digest[32]; br_sha256_context h; br_sha256_init(&h); br_sha256_update(&h, der, n); br_sha256_out(&h, digest);
    char dir[600], path[800]; snprintf(dir, sizeof(dir), "%s/trust", root); CHECK(!mkdir(dir, 0700));
    int o = snprintf(path, sizeof(path), "%s/", dir); for (int i = 0; i < 32; i++) o += snprintf(path + o, sizeof(path) - (size_t)o, "%02x", digest[i]);
    snprintf(path + o, sizeof(path) - (size_t)o, ".cer");
    FILE *f = fopen(path, "wb"); CHECK(f && fwrite(der, 1, n, f) == n && !fclose(f)); free(der);
    CHECK(!setenv("CIUKI_HOST_TRUST_DIR", dir, 1));
}
static void test_tls(void)
{
    CHECK(mail_security_for_port(MAIL_PROTO_POP3, 110) == MAIL_SECURITY_STARTTLS && mail_security_for_port(MAIL_PROTO_POP3, 995) == MAIL_SECURITY_SSL);
    CHECK(mail_security_for_port(MAIL_PROTO_SMTP, 587) == MAIL_SECURITY_STARTTLS && mail_security_for_port(MAIL_PROTO_SMTP, 465) == MAIL_SECURITY_SSL);
    CHECK(mail_default_port(MAIL_PROTO_IMAP, 1) == 993 && mail_default_port(MAIL_PROTO_NNTP, 1) == 563 && mail_default_port(MAIL_PROTO_SMTP, 0) == 25);
    struct mail_account a = {.id = "mail1", .name = "P", .kind = MAIL_ACCOUNT_MAIL, .server = "fixture.test", .port = 995, .smtp = "fixture.test", .smtp_port = 465,
        .user = "owner", .email = "owner@x.test", .smtp_auth = 1, .leave_on_server = 1, .security = MAIL_SECURITY_SSL, .smtp_security = MAIL_SECURITY_SSL};
    struct peer p; struct net_ctx ctx; struct mail_result r = {0};
    char *m; size_t n; struct mail_summary *list; unsigned count, before;
    CHECK(!store_list(&store, "Inbox", &list, &before)); free(list);
    /* POP3S: TLS from the first byte; new UIDLs are downloaded through it. */
    CHECK(!store_uidl_add(&store, "tls1", "x"));
    a.id[0] = 0; strcpy(a.id, "tls1");
    struct mail_net net = start_tls_peer(&p, &ctx, "fixture.test", 995, pop_script, 0, 1, 0);
    int e = pop3_receive(&net, &store, &a, "secret", &r); join_peer();
    if (e) { fprintf(stderr, "pop3s %d %s\n", e, net.error); abort(); }
    CHECK(r.received == 2 && !strncmp(p.log, "[TLS]\nCAPA\nUSER owner\nPASS secret\nUIDL\nRETR 1\n", 46));   /* round 2: RFC 2449 CAPA first */
    CHECK(!store_list(&store, "Inbox", &list, &count) && count == before + 2); free(list);
    /* POP3 STLS (RFC 2595) on port 110: the credentials travel after the handshake. */
    a.port = 110; a.security = MAIL_SECURITY_STARTTLS; strcpy(a.id, "tls2"); memset(&r, 0, sizeof(r));
    net = start_tls_peer(&p, &ctx, "fixture.test", 110, pop_script, 0, 0, 0);
    CHECK(!pop3_receive(&net, &store, &a, "secret", &r)); join_peer();
    CHECK(r.received == 2 && strstr(p.log, "STLS\n[TLS]\nCAPA\nUSER owner\nPASS secret\n"));
    /* fx-mail round 2: inside TLS a greeting timestamp does not select APOP (decision D3). */
    memset(&r, 0, sizeof(r)); net = start_tls_peer(&p, &ctx, "fixture.test", 110, pop_script, 4, 0, 0);
    CHECK(!pop3_receive(&net, &store, &a, "secret", &r)); join_peer();
    CHECK(strstr(p.log, "STLS\n[TLS]\nCAPA\nUSER owner\nPASS secret\n") && !strstr(p.log, "APOP"));
    /* fx-mail round 3 (D6): with Secure Password Authentication APOP is used inside TLS as well. */
    { struct mail_account spa = a; spa.spa = 1; strcpy(spa.user, "mrose");
      memset(&r, 0, sizeof(r)); net = start_tls_peer(&p, &ctx, "fixture.test", 110, pop_script, 4, 0, 0);
      CHECK(!pop3_receive(&net, &store, &spa, "tanstaaf", &r)); join_peer();
      CHECK(strstr(p.log, "STLS\n[TLS]\nCAPA\nAPOP mrose c4c9334bac560ecc979e58001b3e22fb\n") && !strstr(p.log, "PASS")); }
    /* Clear text after the STLS reply is refused (command injection), before any credential. */
    strcpy(a.id, "tls3"); memset(&r, 0, sizeof(r));
    net = start_tls_peer(&p, &ctx, "fixture.test", 110, pop_script, 3, 0, 0);
    CHECK(pop3_receive(&net, &store, &a, "secret", &r) == -EPROTO && !r.received); join_peer();
    CHECK(!strstr(p.log, "USER") && !strstr(p.log, "PASS"));
    /* A certificate the store does not trust: refused with the reason, no credentials sent. */
    a.port = 995; a.security = MAIL_SECURITY_SSL; strcpy(a.id, "tls4");
    strcpy(a.server, "untrusted.test");
    net = start_tls_peer(&p, &ctx, "untrusted.test", 995, pop_script, 0, 1, 1);
    CHECK(pop3_receive(&net, &store, &a, "secret", &r) == -ECONNABORTED && strstr(net.error, "not trusted")); join_peer();
    CHECK(!strstr(p.log, "USER"));
    /* The trusted fixture certificate presented for another server name. */
    strcpy(a.server, "other.test");
    net = start_tls_peer(&p, &ctx, "other.test", 995, pop_script, 0, 1, 0);
    CHECK(pop3_receive(&net, &store, &a, "secret", &r) == -ECONNABORTED && strstr(net.error, "server name")); join_peer();
    strcpy(a.server, "fixture.test");
    /* A numeric server address cannot be verified against a certificate. */
    strcpy(a.server, "192.0.2.1"); { struct net_ctx direct; int sv[2]; CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, sv)); direct = (struct net_ctx){sv[0], "192.0.2.1", 995, 0};
        net.ctx = &direct; CHECK(pop3_receive(&net, &store, &a, "secret", &r) == -ECONNABORTED && strstr(net.error, "numeric")); close(sv[1]); }
    strcpy(a.server, "fixture.test");
    /* SMTPS on 465 and SMTP STARTTLS on 587 (RFC 3207: EHLO again after TLS). */
    struct mime_compose c = {.from = "Owner <owner@x.test>", .to = "ann@x.test", .subject = "TLS", .body = "over TLS\n", .date = 1794418200, .serial = 9};
    char f[24]; CHECK(!mime_build(&c, &m, &n) && !store_add(&store, "Outbox", m, n, 0, f)); free(m);
    memset(&r, 0, sizeof(r)); net = start_tls_peer(&p, &ctx, "fixture.test", 465, smtp_script, 0, 1, 0);
    CHECK(!smtp_send_outbox(&net, &store, &a, "secret", &r) && r.sent == 1); join_peer();
    CHECK(!strncmp(p.log, "[TLS]\nEHLO ciukios\nAUTH PLAIN", 29) && strstr(p.data, "over TLS"));
    /* fx-mail: inside TLS PLAIN wins over an advertised CRAM-MD5. */
    CHECK(!mime_build(&c, &m, &n) && !store_add(&store, "Outbox", m, n, 0, f)); free(m);
    memset(&r, 0, sizeof(r)); net = start_tls_peer(&p, &ctx, "fixture.test", 465, smtp_script, 3, 1, 0);
    CHECK(!smtp_send_outbox(&net, &store, &a, "secret", &r) && r.sent == 1); join_peer();
    CHECK(!strncmp(p.log, "[TLS]\nEHLO ciukios\nAUTH PLAIN", 29) && !strstr(p.log, "CRAM"));
    CHECK(!mime_build(&c, &m, &n) && !store_add(&store, "Outbox", m, n, 0, f)); free(m);
    a.smtp_port = 587; a.smtp_security = MAIL_SECURITY_STARTTLS; memset(&r, 0, sizeof(r));
    net = start_tls_peer(&p, &ctx, "fixture.test", 587, smtp_script, 0, 0, 0);
    CHECK(!smtp_send_outbox(&net, &store, &a, "secret", &r) && r.sent == 1); join_peer();
    CHECK(strstr(p.log, "EHLO ciukios\nSTARTTLS\n[TLS]\nEHLO ciukios\nAUTH PLAIN"));
    /* A server that does not offer STARTTLS is never used in clear text. */
    CHECK(!mime_build(&c, &m, &n) && !store_add(&store, "Outbox", m, n, 0, f)); free(m);
    memset(&r, 0, sizeof(r)); net = start_tls_peer(&p, &ctx, "fixture.test", 587, smtp_script, 2, 0, 0);
    CHECK(smtp_send_outbox(&net, &store, &a, "secret", &r) == -EOPNOTSUPP && !r.sent && !strcmp(net.error, "STARTTLS")); join_peer();
    CHECK(!strstr(p.log, "AUTH") && !strstr(p.log, "MAIL FROM"));
    CHECK(!store_delete(&store, "Outbox", f));
    /* NNTPS on 563 and NNTP STARTTLS (RFC 4642, 382). */
    struct mail_account news = {.id = "news1", .name = "N", .kind = MAIL_ACCOUNT_NEWS, .server = "fixture.test", .port = 563, .user = "reader", .security = MAIL_SECURITY_SSL};
    unsigned groups;
    net = start_tls_peer(&p, &ctx, "fixture.test", 563, nntp_script, 0, 1, 0);
    CHECK(!nntp_list_groups(&net, &store, &news, NULL, &groups) && groups == 3); join_peer();
    news.port = 119; news.security = MAIL_SECURITY_STARTTLS;
    net = start_tls_peer(&p, &ctx, "fixture.test", 119, nntp_script, 0, 0, 0);
    CHECK(!nntp_list_groups(&net, &store, &news, NULL, &groups) && groups == 3); join_peer();
    CHECK(!strncmp(p.log, "STARTTLS\n[TLS]\nLIST\n", 20));
    /* Accounts keep the security choices (version 2), version 1 files still load. */
    struct mail_account saved[2] = {a, news}, back[MAIL_ACCOUNTS];
    CHECK(!store_accounts_save(&store, saved, 2) && store_accounts_load(&store, back, MAIL_ACCOUNTS) == 2);
    CHECK(back[0].security == MAIL_SECURITY_SSL && back[0].smtp_security == MAIL_SECURITY_STARTTLS && back[0].smtp_port == 587 && !strcmp(back[0].server, "fixture.test"));
    CHECK(back[1].security == MAIL_SECURITY_STARTTLS && !back[1].imap && back[1].kind == MAIL_ACCOUNT_NEWS);
    saved[0].imap = 1; CHECK(!store_accounts_save(&store, saved, 1) && store_accounts_load(&store, back, MAIL_ACCOUNTS) == 1 && back[0].imap);
    char path[700]; snprintf(path, sizeof(path), "%s/mail/accounts.cfg", root);
    FILE *v1 = fopen(path, "w"); CHECK(v1);
    fputs("CiukiOS Mail Accounts 1\nold1\t1\tOld\tpop.test\t110\tsmtp.test\t25\tu\tU\tu@x.test\t\t1\t0\t0\n", v1); CHECK(!fclose(v1));
    CHECK(store_accounts_load(&store, back, MAIL_ACCOUNTS) == 1 && !back[0].security && !back[0].imap && back[0].leave_on_server && !strcmp(back[0].server, "pop.test"));
    { struct mail_account bad = a; bad.security = 3; CHECK(!store_account_valid(&bad)); bad = news; bad.imap = 1; CHECK(!store_account_valid(&bad)); }
    puts("PASS tls");
}

/* ---- IMAP4rev1 (RFC 3501) ---- */
struct imap_message { unsigned long uid; unsigned flags; const char *body; int deleted; };   /* flags: 1 \Seen, 2 \Answered */
static struct { unsigned long validity; struct imap_message inbox[8]; unsigned count; int logindisabled, starttls, special_sent, appends, cram, idle, idle_mode; char appended[1024], append_box[64]; } srv;
static void imap_fetch_line(struct peer *p, unsigned seq, const struct imap_message *m, int body)
{
    char head[256]; const char *flags = m->flags == 3 ? "\\Seen \\Answered" : m->flags == 1 ? "\\Seen" : m->flags == 2 ? "\\Answered" : "";
    if (!body) { snprintf(head, sizeof(head), "* %u FETCH (FLAGS (%s) UID %lu)\r\n", seq, flags, m->uid); peer_send(p, head); return; }
    snprintf(head, sizeof(head), "* %u FETCH (UID %lu RFC822.SIZE %zu FLAGS (%s) BODY[] {%zu}\r\n", seq, m->uid, strlen(m->body), flags, strlen(m->body));
    peer_send(p, head); peer_send(p, m->body); peer_send(p, ")\r\n");
}
static void imap_script(struct peer *p)
{
    char line[512], out[512], tag[16], *at; int selected = 0;
    peer_send(p, "* OK IMAP4rev1 fixture ready\r\n");
    while (!peer_line(p, line, sizeof(line))) {
        if (!(at = strchr(line, ' ')) || (size_t)(at - line) >= sizeof(tag)) { peer_send(p, "* BAD\r\n"); continue; }
        memcpy(tag, line, (size_t)(at - line)); tag[at - line] = 0; const char *cmd = at + 1;
        #define DONE(text) do { snprintf(out, sizeof(out), "%s %s\r\n", tag, text); peer_send(p, out); } while (0)
        if (!strcmp(cmd, "STARTTLS")) { DONE("OK Begin TLS negotiation now"); peer_tls(p); }
        else if (!strcmp(cmd, "CAPABILITY")) {
            peer_send(p, srv.logindisabled ? "* CAPABILITY IMAP4rev1 LOGINDISABLED AUTH=PLAIN\r\n" : srv.cram ? "* CAPABILITY IMAP4rev1 STARTTLS AUTH=PLAIN AUTH=CRAM-MD5\r\n" : srv.idle ? "* CAPABILITY IMAP4rev1 STARTTLS AUTH=PLAIN IDLE\r\n" : "* CAPABILITY IMAP4rev1 STARTTLS AUTH=PLAIN\r\n"); DONE("OK");
        } else if (!strcmp(cmd, "EXAMINE \"INBOX\"")) {                 /* fx-mail round 2: IDLE (RFC 2177 section 3 example) */
            peer_send(p, "* 2 EXISTS\r\n* 0 RECENT\r\n* OK [UIDVALIDITY 1000] UIDs valid\r\n"); DONE("OK [READ-ONLY] EXAMINE completed");
        } else if (!strcmp(cmd, "IDLE")) {
            int mode = p->option >= 10 ? p->option - 10 : srv.idle_mode;   /* round 3: a mode per peer (several accounts at once) */
            if (mode == 4) peer_send(p, "+ idling\r\n* 3 EXISTS\r\n");   /* both in one write (one TLS record) */
            else peer_send(p, "+ idling\r\n");
            if (mode == 1) { struct timespec d = {0, 200000000}; nanosleep(&d, NULL); peer_send(p, "* 3 EXISTS\r\n"); }
            if (mode == 3) { struct timespec d = {0, 100000000}; nanosleep(&d, NULL); peer_send(p, "* BYE server shutting down\r\n"); return; }
            CHECK(!peer_line(p, line, sizeof(line)) && !strcmp(line, "DONE"));
            DONE("OK IDLE terminated");
        } else if (!strcmp(cmd, "AUTHENTICATE CRAM-MD5")) {               /* fx-mail round 2: the RFC 2195 example exchange */
            peer_send(p, "+ PDE4OTYuNjk3MTcwOTUyQHBvc3RvZmZpY2UucmVzdG9uLm1jaS5uZXQ+\r\n"); CHECK(!peer_line(p, line, sizeof(line)));
            DONE(srv.cram == 1 && !strcmp(line, "dGltIGI5MTNhNjAyYzdlZGE3YTQ5NWI0ZTZlNzMzNGQzODkw") ? "OK CRAM authentication successful" : "NO [AUTHENTICATIONFAILED] bad");
        } else if (!strncmp(cmd, "LOGIN ", 6)) { if (srv.logindisabled) DONE("BAD disabled"); else DONE(strcmp(cmd + 6, "\"owner\" \"se\\\"cret\"") ? "NO [AUTHENTICATIONFAILED] bad" : "OK LOGIN completed"); }
        else if (!strcmp(cmd, "AUTHENTICATE PLAIN")) {
            peer_send(p, "+ \r\n"); CHECK(!peer_line(p, line, sizeof(line)));
            DONE(strcmp(line, "AG93bmVyAHNlImNyZXQ=") ? "NO bad" : "OK AUTHENTICATE completed");
        } else if (!strcmp(cmd, "LIST \"\" \"*\"")) {
            peer_send(p, "* LIST (\\HasChildren \\Noselect) \"/\" \"Archive\"\r\n* LIST (\\HasNoChildren) \"/\" \"Archive/Arch&AOk-\"\r\n* LIST () \"/\" inbox\r\n");
            if (srv.special_sent) peer_send(p, "* LIST (\\HasNoChildren \\Sent) \"/\" \"Posta inviata\"\r\n");   /* RFC 6154 */
            DONE("OK");
        } else if (!strncmp(cmd, "APPEND ", 7)) {                       /* round 4: APPEND mailbox (\Seen) {n} */
            const char *brace = strrchr(cmd, '{'); unsigned long n = brace ? strtoul(brace + 1, NULL, 10) : 0;
            CHECK(brace && strstr(cmd, " (\\Seen) {") && n < sizeof(srv.appended));
            snprintf(srv.append_box, sizeof(srv.append_box), "%.*s", (int)(strstr(cmd, " (\\Seen)") - (cmd + 7)), cmd + 7);
            peer_send(p, "+ Ready for literal data\r\n");
            size_t got = 0;
            while (got < n) { CHECK(!peer_line(p, line, sizeof(line))); size_t k = strlen(line); CHECK(got + k + 2 <= n); memcpy(srv.appended + got, line, k); memcpy(srv.appended + got + k, "\r\n", 2); got += k + 2; }
            srv.appended[got] = 0; CHECK(!peer_line(p, line, sizeof(line)) && !line[0]);   /* the CRLF that ends the command */
            srv.appends++; DONE("OK [APPENDUID 42 1] APPEND completed");
        } else if (!strncmp(cmd, "CREATE ", 7) || !strncmp(cmd, "RENAME ", 7) || !strncmp(cmd, "DELETE ", 7)) {
            DONE(strstr(cmd, "\"Forbidden\"") ? "NO [NOPERM] not allowed" : "OK completed");
        } else if (!strncmp(cmd, "SELECT ", 7)) {
            selected = !strcmp(cmd + 7, "\"INBOX\"") ? 1 : 2;
            unsigned live = 0; for (unsigned i = 0; i < srv.count; i++) live += !srv.inbox[i].deleted;
            snprintf(out, sizeof(out), "* %u EXISTS\r\n* 0 RECENT\r\n* OK [UIDVALIDITY %lu] UIDs valid\r\n", selected == 1 ? live : 1, selected == 1 ? srv.validity : 42ul); peer_send(p, out);
            DONE("OK [READ-WRITE] SELECT completed");
        } else if (!strncmp(cmd, "UID FETCH ", 10)) {
            unsigned long lo = strtoul(cmd + 10, &at, 10), hi = 0; int star = !strncmp(at, ":*", 2), body = strstr(cmd, "BODY.PEEK[]") != NULL;
            if (!star) hi = strtoul(at + 1, NULL, 10);
            if (selected == 2) { static const struct imap_message other = {7, 1, "Subject: archived\r\n\r\nold\r\n", 0}; if (star || other.uid <= hi) imap_fetch_line(p, 1, &other, body); }
            else {
                unsigned seq = 0, sent = 0; const struct imap_message *last = NULL; unsigned last_seq = 0;
                for (unsigned i = 0; i < srv.count; i++) {
                    if (srv.inbox[i].deleted) continue;
                    seq++; last = &srv.inbox[i]; last_seq = seq;
                    if (srv.inbox[i].uid >= lo && (star || srv.inbox[i].uid <= hi)) { imap_fetch_line(p, seq, &srv.inbox[i], body); sent++; }
                }
                if (star && !sent && last) imap_fetch_line(p, last_seq, last, body);   /* n:* always includes the highest UID (RFC 3501 6.4.8) */
            }
            DONE("OK FETCH completed");
        } else if (!strncmp(cmd, "UID STORE ", 10)) {
            unsigned long uid = strtoul(cmd + 10, &at, 10); int add = strstr(at, "+FLAGS") != NULL;
            unsigned bits = (strstr(at, "\\Seen") ? 1u : 0) | (strstr(at, "\\Answered") ? 2u : 0);
            for (unsigned i = 0; i < srv.count; i++) if (srv.inbox[i].uid == uid) {
                if (strstr(at, "\\Deleted")) srv.inbox[i].deleted = 2;      /* marked; gone at EXPUNGE */
                else srv.inbox[i].flags = add ? srv.inbox[i].flags | bits : srv.inbox[i].flags & ~bits;
            }
            DONE("OK STORE completed");
        } else if (!strcmp(cmd, "EXPUNGE")) {
            unsigned seq = 0;
            for (unsigned i = 0; i < srv.count; i++) { if (srv.inbox[i].deleted == 1) continue; seq++; if (srv.inbox[i].deleted == 2) { srv.inbox[i].deleted = 1; snprintf(out, sizeof(out), "* %u EXPUNGE\r\n", seq--); peer_send(p, out); } }
            DONE("OK EXPUNGE completed");
        } else if (!strcmp(cmd, "LOGOUT")) { peer_send(p, "* BYE logging out\r\n"); DONE("OK LOGOUT completed"); return; }
        else DONE("BAD unknown");
        #undef DONE
    }
}
static int folder_count(const char *folder) { struct mail_summary *list; unsigned n; if (store_list(&store, folder, &list, &n)) return -1; free(list); return (int)n; }
static void test_imap(void)
{
    char v[256];
    CHECK(!store_imap_encode("Archive/Arch\xc3\xa9", v, sizeof(v)) && !strcmp(v, "Archive%2FArch\xc3\xa9") && !store_imap_decode(v, v, sizeof(v)) && !strcmp(v, "Archive/Arch\xc3\xa9"));
    CHECK(!store_imap_encode(".hidden%", v, sizeof(v)) && !strcmp(v, "%2Ehidden%25") && store_valid_folder("IMAP/imap1/Archive%2FArch&AOk-") && !store_valid_folder("IMAP/imap1/a/b"));
    CHECK(store_create_folder(&store, "IMAP") == -EINVAL);
    imap_display_name("Archive/Arch&AOk-", v, sizeof(v)); CHECK(!strcmp(v, "Archive/Arch\xc3\xa9"));
    imap_display_name("&ZeVnLIqe-&-", v, sizeof(v)); CHECK(!strcmp(v, "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e&"));
    struct mail_account a = {.id = "imap1", .name = "I", .kind = MAIL_ACCOUNT_MAIL, .imap = 1, .server = "imap.test", .port = 143, .smtp = "smtp.test", .smtp_port = 25,
        .user = "owner", .email = "owner@x.test"};
    memset(&srv, 0, sizeof(srv)); srv.validity = 1000;
    srv.inbox[0] = (struct imap_message){3, 1, "Subject: three\r\nDate: Mon, 1 Jan 2024 00:00:00 +0000\r\n\r\nread on the server\r\n", 0};
    srv.inbox[1] = (struct imap_message){5, 0, "Subject: five\r\nDate: Tue, 2 Jan 2024 00:00:00 +0000\r\n\r\n{12}\r\nnew ) text\r\n", 0};
    srv.count = 2;
    struct peer p; struct net_ctx ctx; struct mail_result r = {0};
    struct mail_net net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    int e = imap_sync(&net, &store, &a, "se\"cret", &r); join_peer();
    if (e) { fprintf(stderr, "imap %d %s\n%s", e, net.error, p.log); abort(); }
    const char *inbox = "IMAP/imap1/INBOX", *arch = "IMAP/imap1/Archive%2FArch&AOk-";
    CHECK(r.received == 3 && folder_count(inbox) == 2 && folder_count(arch) == 1);
    CHECK(strstr(p.log, "a2 LOGIN \"owner\" \"se\\\"cret\"\na3 LIST \"\" \"*\"\na4 SELECT \"Archive/Arch&AOk-\"\n") && !strstr(p.log, "SELECT \"Archive\"\n"));
    char names[4][128]; CHECK(store_imap_folders(&store, "imap1", names, 4) == 2 && !strcmp(names[0], "Archive%2FArch&AOk-") && !strcmp(names[1], "INBOX"));
    struct mail_summary *list; unsigned n; CHECK(!store_list(&store, inbox, &list, &n) && n == 2);
    char five[24] = "", three[24] = "";
    for (unsigned i = 0; i < n; i++) { if (!strcmp(list[i].subject, "five")) strcpy(five, list[i].file); if (!strcmp(list[i].subject, "three")) strcpy(three, list[i].file); }
    CHECK(five[0] && three[0] && store_flags(&store, inbox, three) == MAIL_FLAG_READ && !store_flags(&store, inbox, five)); free(list);
    char *m; size_t len; CHECK(!store_read(&store, inbox, five, &m, &len) && strstr(m, "{12}\r\nnew ) text\r\n")); free(m);
    /* Nothing new: n:* returns the newest message again, which is not stored twice. */
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(!imap_sync(&net, &store, &a, "se\"cret", &r) && !r.received && folder_count(inbox) == 2); join_peer();
    /* Local changes go up (read mark, deletion with EXPUNGE), the server's come down (\Answered), new mail arrives. */
    CHECK(!store_set_flags(&store, inbox, five, MAIL_FLAG_READ) && !store_move(&store, inbox, three, "Deleted Items"));
    srv.inbox[2] = (struct imap_message){9, 2, "Subject: nine\r\n\r\nreplied elsewhere\r\n", 0}; srv.count = 3;
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(!imap_sync(&net, &store, &a, "se\"cret", &r) && r.received == 1); join_peer();
    CHECK(strstr(p.log, "UID STORE 3 +FLAGS.SILENT (\\Deleted)\n") && strstr(p.log, "UID STORE 5 +FLAGS.SILENT (\\Seen)\n") && strstr(p.log, "EXPUNGE\n"));
    CHECK(srv.inbox[0].deleted == 1 && srv.inbox[1].flags == 1 && folder_count(inbox) == 2);
    CHECK(!store_list(&store, inbox, &list, &n) && n == 2); char nine[24] = "";
    for (unsigned i = 0; i < n; i++) if (!strcmp(list[i].subject, "nine")) strcpy(nine, list[i].file);
    CHECK(nine[0] && store_flags(&store, inbox, nine) == MAIL_FLAG_REPLIED); free(list);
    /* The server marks five unread and expunges nine elsewhere: both reach the cache. */
    srv.inbox[1].flags = 0; srv.inbox[2].deleted = 1;
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(!imap_sync(&net, &store, &a, "se\"cret", &r)); join_peer();
    CHECK(folder_count(inbox) == 1 && !store_flags(&store, inbox, five) && !strstr(p.log, "UID STORE"));
    /* A new UIDVALIDITY voids the cache: everything is downloaded again. */
    srv.validity = 2000; memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(!imap_sync(&net, &store, &a, "se\"cret", &r) && r.received == 1 && folder_count(inbox) == 1); join_peer();
    /* Wrong password; LOGINDISABLED with STARTTLS then AUTHENTICATE PLAIN (RFC 4616). */
    net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(imap_sync(&net, &store, &a, "wrong", &r) == -EPERM && strstr(net.error, "AUTHENTICATIONFAILED")); join_peer();
    srv.logindisabled = 1; a.security = MAIL_SECURITY_STARTTLS; strcpy(a.server, "fixture.test");
    memset(&r, 0, sizeof(r)); net = start_tls_peer(&p, &ctx, "fixture.test", 143, imap_script, 0, 0, 0);
    e = imap_sync(&net, &store, &a, "se\"cret", &r); join_peer();
    if (e) { fprintf(stderr, "imap starttls %d %s\n%s", e, net.error, p.log); abort(); }
    CHECK(strstr(p.log, "a1 STARTTLS\n[TLS]\na2 CAPABILITY\na3 AUTHENTICATE PLAIN\n") && !strstr(p.log, "LOGIN"));
    /* IMAPS on 993. */
    a.security = MAIL_SECURITY_SSL; a.port = 993; srv.logindisabled = 0;
    net = start_tls_peer(&p, &ctx, "fixture.test", 993, imap_script, 0, 1, 0);
    CHECK(!imap_sync(&net, &store, &a, "se\"cret", &r)); join_peer();
    CHECK(!strncmp(p.log, "[TLS]\na1 CAPABILITY\na2 LOGIN", 28));
    /* round 4: sent messages are copied to the server's Sent folder (RFC 6154 \Sent first, else "Sent Items" created) */
    a.security = MAIL_SECURITY_NONE; a.port = 143; srv.starttls = 0; snprintf(a.server, sizeof(a.server), "imap.test");
    char file[24], other[24]; static const char sent_message[] = "From: owner@test\nTo: ann@x.test\nSubject: copy\n\nkept on the server\n";
    CHECK(!store_add(&store, "Sent Items", sent_message, sizeof(sent_message) - 1, MAIL_FLAG_READ | MAIL_FLAG_UPLOAD, file));
    CHECK(!store_add(&store, "Sent Items", "Subject: local\n\nnot uploaded\n", 30, MAIL_FLAG_READ, other));
    srv.special_sent = 1; srv.appends = 0; memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    e = imap_sync(&net, &store, &a, "se\"cret", &r); join_peer();
    if (e) { fprintf(stderr, "imap append %d %s\n%s", e, net.error, p.log); abort(); }
    CHECK(srv.appends == 1 && !strcmp(srv.append_box, "\"Posta inviata\"") && !strstr(p.log, "CREATE"));
    CHECK(!strcmp(srv.appended, "From: owner@test\r\nTo: ann@x.test\r\nSubject: copy\r\n\r\nkept on the server\r\n"));
    CHECK(store_flags(&store, "Sent Items", file) == MAIL_FLAG_READ && store_flags(&store, "Sent Items", other) == MAIL_FLAG_READ);
    CHECK(!store_set_flags(&store, "Sent Items", file, MAIL_FLAG_READ | MAIL_FLAG_UPLOAD));
    srv.special_sent = 0; srv.appends = 0; net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(!imap_sync(&net, &store, &a, "se\"cret", &r)); join_peer();
    CHECK(srv.appends == 1 && strstr(p.log, " CREATE \"Sent Items\"\n") && !strcmp(srv.append_box, "\"Sent Items\"") && store_flags(&store, "Sent Items", file) == MAIL_FLAG_READ);
    /* nothing left to upload: no LIST for the Sent folder and no APPEND */
    srv.appends = 0; net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(!imap_sync(&net, &store, &a, "se\"cret", &r) && !srv.appends); join_peer();
    /* server folders: modified UTF-7 names, the local cache follows a rename and goes with a delete */
    char enc[64];
    CHECK(!imap_encode_name("Ciuki & co", enc, sizeof(enc)) && !strcmp(enc, "Ciuki &- co"));
    CHECK(!imap_encode_name("\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e", enc, sizeof(enc)) && !strcmp(enc, "&ZeVnLIqe-"));
    CHECK(!imap_encode_name("Arch\xc3\xa9", enc, sizeof(enc)) && !strcmp(enc, "Arch&AOk-") && imap_encode_name("bad\x01", enc, sizeof(enc)) == -EINVAL);
    net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(!imap_folder(&net, &store, &a, "se\"cret", IMAP_CREATE, "Bozze \xc3\xa8", NULL)); join_peer();
    CHECK(strstr(p.log, " CREATE \"Bozze &AOg-\"\n"));
    CHECK(folder_count(arch) == 1);
    net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(!imap_folder(&net, &store, &a, "se\"cret", IMAP_RENAME, "Archive/Arch\xc3\xa9", "Old mail")); join_peer();
    CHECK(strstr(p.log, " RENAME \"Archive/Arch&AOk-\" \"Old mail\"\n") && folder_count("IMAP/imap1/Old mail") == 1);
    char gone[600]; CHECK(!store_folder_dir(&store, arch, gone, sizeof(gone)) && access(gone, F_OK));
    net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(!imap_folder(&net, &store, &a, "se\"cret", IMAP_DELETE, "Old mail", NULL)); join_peer();
    CHECK(strstr(p.log, " DELETE \"Old mail\"\n") && !store_folder_dir(&store, "IMAP/imap1/Old mail", gone, sizeof(gone)) && access(gone, F_OK));
    net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(imap_folder(&net, &store, &a, "se\"cret", IMAP_DELETE, "Forbidden", NULL) == -EACCES); join_peer();
    CHECK(imap_folder(&net, &store, &a, "se\"cret", IMAP_DELETE, "inbox", NULL) == -EPERM);
    /* fx-mail round 2: AUTHENTICATE CRAM-MD5 (RFC 2195 example) first without TLS, LOGIN after a refusal, LOGIN inside TLS. */
    struct mail_account tim = a; strcpy(tim.user, "tim");
    srv.cram = 1; net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(!imap_folder(&net, &store, &tim, "tanstaaftanstaaf", IMAP_CREATE, "Cram", NULL)); join_peer();
    CHECK(strstr(p.log, "a1 CAPABILITY\na2 AUTHENTICATE CRAM-MD5\ndGltIGI5MTNhNjAyYzdlZGE3YTQ5NWI0ZTZlNzMzNGQzODkw\na3 CREATE \"Cram\"\n") && !strstr(p.log, "LOGIN \""));
    srv.cram = 2; net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(!imap_folder(&net, &store, &a, "se\"cret", IMAP_CREATE, "Cram", NULL)); join_peer();
    CHECK(strstr(p.log, "a2 AUTHENTICATE CRAM-MD5\n") && strstr(p.log, "a3 LOGIN \"owner\" \"se\\\"cret\"\na4 CREATE"));
    net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(imap_folder(&net, &store, &tim, "wrong", IMAP_CREATE, "Cram", NULL) == -EPERM); join_peer();
    srv.cram = 1; a.security = MAIL_SECURITY_SSL; a.port = 993; snprintf(a.server, sizeof(a.server), "fixture.test");
    net = start_tls_peer(&p, &ctx, "fixture.test", 993, imap_script, 0, 1, 0);
    CHECK(!imap_folder(&net, &store, &a, "se\"cret", IMAP_CREATE, "Cram", NULL)); join_peer();
    CHECK(strstr(p.log, "a2 LOGIN") && !strstr(p.log, "CRAM-MD5\n"));
    /* fx-mail round 3 (D6): Secure Password Authentication: CRAM-MD5 also inside TLS, a refusal is final, no LOGIN ever. */
    { struct mail_account spa = tim; spa.spa = 1; spa.security = MAIL_SECURITY_SSL; spa.port = 993; snprintf(spa.server, sizeof(spa.server), "fixture.test");
      net = start_tls_peer(&p, &ctx, "fixture.test", 993, imap_script, 0, 1, 0);
      CHECK(!imap_folder(&net, &store, &spa, "tanstaaftanstaaf", IMAP_CREATE, "Cram", NULL)); join_peer();
      CHECK(strstr(p.log, "AUTHENTICATE CRAM-MD5\n") && !strstr(p.log, "LOGIN \""));
      spa.security = MAIL_SECURITY_NONE; spa.port = 143; snprintf(spa.server, sizeof(spa.server), "imap.test");
      srv.cram = 2; net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
      CHECK(imap_folder(&net, &store, &spa, "tanstaaftanstaaf", IMAP_CREATE, "Cram", NULL) == -EPERM); join_peer();
      CHECK(strstr(p.log, "AUTHENTICATE CRAM-MD5\n") && !strstr(p.log, "LOGIN \"") && !strstr(p.log, "AUTHENTICATE PLAIN"));
      srv.cram = 0; net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
      CHECK(imap_folder(&net, &store, &spa, "tanstaaftanstaaf", IMAP_CREATE, "Cram", NULL) == -EOPNOTSUPP && strstr(net.error, "CRAM-MD5")); join_peer();
      CHECK(!strstr(p.log, "LOGIN \"") && !strstr(p.log, "AUTHENTICATE")); }
    srv.cram = 0; a.security = MAIL_SECURITY_NONE; a.port = 143; snprintf(a.server, sizeof(a.server), "imap.test");
    /* fx-mail round 2: IDLE (RFC 2177): new mail, the time limit, the stop flag, no IDLE capability, BYE, IMAPS, and imap_sync's report. */
    volatile int stop = 0;
    srv.idle = 1; srv.idle_mode = 1; net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(imap_idle(&net, &a, "se\"cret", 10000, &stop) == 1); join_peer();
    CHECK(strstr(p.log, "a2 LOGIN \"owner\" \"se\\\"cret\"\na3 EXAMINE \"INBOX\"\na4 IDLE\nDONE\na5 LOGOUT\n"));
    srv.idle_mode = 0; net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    uint64_t t0 = mail_now_ms(); CHECK(imap_idle(&net, &a, "se\"cret", 400, &stop) == 0 && mail_now_ms() - t0 >= 400); join_peer();
    CHECK(strstr(p.log, "a4 IDLE\nDONE\na5 LOGOUT\n"));
    stop = 1; net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(imap_idle(&net, &a, "se\"cret", 10000, &stop) == 0); join_peer(); stop = 0;
    CHECK(strstr(p.log, "a4 IDLE\nDONE\na5 LOGOUT\n"));
    srv.idle_mode = 3; net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(imap_idle(&net, &a, "se\"cret", 10000, &stop) == -ECONNRESET && strstr(net.error, "shutting down")); join_peer();
    srv.idle = 0; net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(imap_idle(&net, &a, "se\"cret", 10000, &stop) == -EOPNOTSUPP); join_peer();
    CHECK(!strstr(p.log, "IDLE") && !strstr(p.log, "EXAMINE"));
    srv.idle = 1; srv.idle_mode = 4; a.security = MAIL_SECURITY_SSL; a.port = 993; snprintf(a.server, sizeof(a.server), "fixture.test");
    net = start_tls_peer(&p, &ctx, "fixture.test", 993, imap_script, 0, 1, 0);
    CHECK(imap_idle(&net, &a, "se\"cret", 10000, &stop) == 1); join_peer();
    CHECK(strstr(p.log, "a4 IDLE\nDONE\na5 LOGOUT\n"));
    a.security = MAIL_SECURITY_NONE; a.port = 143; snprintf(a.server, sizeof(a.server), "imap.test");
    memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(!imap_sync(&net, &store, &a, "se\"cret", &r) && r.idle == 1); join_peer();
    srv.idle = 0; memset(&r, 0, sizeof(r)); net = start_peer(&p, &ctx, "imap.test", 143, imap_script, 0);
    CHECK(!imap_sync(&net, &store, &a, "se\"cret", &r) && r.idle == 0); join_peer();
    srv.idle_mode = 0;
    /* fx-mail round 3: IDLE on two accounts at once, one connection each. */
    srv.idle = 1;
    { struct mail_account b = a; snprintf(b.id, sizeof(b.id), "imap2"); snprintf(b.server, sizeof(b.server), "imap2.test");
      struct imap_idle_account list[IMAP_IDLE_ACCOUNTS + 1] = {{&a, "se\"cret", 0, ""}, {&b, "se\"cret", 0, ""}};
      struct peer q; struct multi_ctx mc; pthread_t other;
      /* the second server reports new mail; the first one ends with DONE and LOGOUT too */
      net = start_two(&p, &q, &mc, &other, 10, 11);
      CHECK(imap_idle_accounts(&net, list, 2, 10000, &stop) == 1 && !list[0].result && list[1].result == 1); join_peer(); pthread_join(other, NULL);
      CHECK(mc.connects == 2 && strstr(p.log, "a4 IDLE\nDONE\na5 LOGOUT\n") && strstr(q.log, "a4 IDLE\nDONE\na5 LOGOUT\n"));
      /* one server closes (BYE): the other goes on until the time limit */
      net = start_two(&p, &q, &mc, &other, 10, 13);
      uint64_t t1 = mail_now_ms();
      CHECK(imap_idle_accounts(&net, list, 2, 500, &stop) == 0 && !list[0].result && list[1].result == -ECONNRESET && strstr(list[1].error, "shutting down")); join_peer(); pthread_join(other, NULL);
      CHECK(mail_now_ms() - t1 >= 500 && strstr(p.log, "a4 IDLE\nDONE\na5 LOGOUT\n"));
      /* every account failed: the first error */
      net = start_two(&p, &q, &mc, &other, 13, 13);
      CHECK(imap_idle_accounts(&net, list, 2, 10000, &stop) == -ECONNRESET && list[0].result == -ECONNRESET && list[1].result == -ECONNRESET); join_peer(); pthread_join(other, NULL);
      CHECK(imap_idle_accounts(&net, list, IMAP_IDLE_ACCOUNTS + 1, 10, &stop) == -EINVAL && imap_idle_accounts(&net, list, 0, 10, &stop) == -EINVAL); }
    srv.idle = 0;
    puts("PASS imap");
}

/* ---- Address Book groups (round 3) ---- */
static void test_groups(void)
{
    char dir[600]; snprintf(dir, sizeof(dir), "%s/groups-book", root); CHECK(!mkdir(dir, 0700));
    static struct people_book book; memset(&book, 0, sizeof(book)); book.count = 2;
    strcpy(book.contact[0].name, "Ann Devon"); strcpy(book.contact[0].email, "ann@x.test");
    strcpy(book.contact[1].name, "Bob Rossi"); strcpy(book.contact[1].email, "bob@x.test");
    static struct wab_group g[WAB_GROUPS]; memset(g, 0, sizeof(g));
    CHECK(wab_groups_load(dir, g, WAB_GROUPS) == 0);
    strcpy(g[0].name, "LAN party"); char bad[64];
    CHECK(!wab_group_set_members(&g[0], &book, "Ann Devon; bob, carl@y.test", bad, sizeof(bad)) && g[0].count == 3);
    CHECK(!strcmp(g[0].member[0], "Ann Devon <ann@x.test>") && !strcmp(g[0].member[1], "Bob Rossi <bob@x.test>") && !strcmp(g[0].member[2], "carl@y.test"));
    CHECK(wab_group_set_members(&g[0], &book, "Ann, Nobody", bad, sizeof(bad)) == -ENOENT && !strcmp(bad, "Nobody") && g[0].count == 3);
    strcpy(g[1].name, "Family"); CHECK(!wab_group_set_members(&g[1], &book, "ann@x.test", bad, sizeof(bad)));
    CHECK(!wab_groups_save(dir, g, 2));
    static struct wab_group back[WAB_GROUPS]; CHECK(wab_groups_load(dir, back, WAB_GROUPS) == 2 && back[0].count == 3 && !strcmp(back[1].member[0], "ann@x.test"));
    char out[512]; CHECK(!wab_expand_groups(back, 2, "lan PARTY; dave@z.test, Family", out, sizeof(out)));
    CHECK(!strcmp(out, "Ann Devon <ann@x.test>, Bob Rossi <bob@x.test>, carl@y.test, dave@z.test, ann@x.test"));
    CHECK(wab_expand_groups(back, 2, "LAN party", out, 20) == -E2BIG);
    CHECK(!wab_group_list(&back[0], out, sizeof(out)) && !strcmp(out, "Ann Devon <ann@x.test>, Bob Rossi <bob@x.test>, carl@y.test"));
    strcpy(g[1].name, "lan party"); CHECK(wab_groups_save(dir, g, 2) == -EEXIST);
    strcpy(g[1].name, "Bad\tname"); CHECK(wab_groups_save(dir, g, 2) == -EINVAL);
    puts("PASS groups");
}

int main(int argc, char **argv)
{
    /* argv: run directory, then the f6-browser fixture CA, fixture.test leaf and key, untrusted leaf and key (DER). */
    CHECK(argc == 7 && strlen(argv[1]) < 400); snprintf(root, sizeof(root), "%s", argv[1]);
    load_server(0, argv[3], argv[4]); load_server(1, argv[5], argv[6]); trust_ca(argv[2]);
    test_mime(); test_charsets(); test_store(); test_pop3(); test_smtp(); test_nntp(); test_tls(); test_imap(); test_wab(); test_groups(); test_ldap();
    for (int i = 0; i < 4; i++) free(loaded[i]);
    puts("PASS mail-news");
    return 0;
}
