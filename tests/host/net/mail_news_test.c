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
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #x); abort(); } } while (0)
static char root[512];

/* ---- scripted peers ---- */
struct peer { int fd; void (*script)(struct peer *); char log[65536]; size_t log_used; char data[65536]; size_t data_used; int option; };
static int peer_line(struct peer *p, char *out, size_t cap)
{
    size_t n = 0;
    for (;;) {
        char c; ssize_t r = recv(p->fd, &c, 1, 0);
        if (r <= 0) return -1;
        if (c == '\n') { if (n && out[n - 1] == '\r') n--; out[n] = 0;
            size_t k = strlen(out); if (p->log_used + k + 2 < sizeof(p->log)) { memcpy(p->log + p->log_used, out, k); p->log_used += k; p->log[p->log_used++] = '\n'; p->log[p->log_used] = 0; }
            return 0; }
        if (n + 1 < cap) out[n++] = c;
    }
}
static void peer_send(struct peer *p, const char *s) { size_t n = strlen(s); CHECK(send(p->fd, s, n, MSG_NOSIGNAL) == (ssize_t)n); }
static void peer_data(struct peer *p)
{
    char line[2048];
    while (!peer_line(p, line, sizeof(line)) && strcmp(line, ".")) {
        size_t k = strlen(line); CHECK(p->data_used + k + 3 < sizeof(p->data));
        memcpy(p->data + p->data_used, line, k); p->data_used += k; memcpy(p->data + p->data_used, "\r\n", 2); p->data_used += 2; p->data[p->data_used] = 0;
    }
}
static void *peer_main(void *arg) { struct peer *p = arg; p->script(p); shutdown(p->fd, SHUT_RDWR); close(p->fd); return NULL; }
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
    c.subject = "bad\r\nInjected: 1"; CHECK(mime_build(&c, &built, &bn) == -EINVAL);
    CHECK(!mime_quote("hello\n>older", "Ann", &out) && strstr(out, "From: Ann\n> hello\n>>older\n")); free(out);
    puts("PASS mime");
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
    char line[512]; peer_send(p, "+OK POP3 ready\r\n");
    while (!peer_line(p, line, sizeof(line))) {
        if (!strcmp(line, "USER owner")) peer_send(p, "+OK\r\n");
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
    puts("PASS pop3");
}

/* ---- SMTP ---- */
static void smtp_script(struct peer *p)
{
    char line[512]; peer_send(p, "220 smtp ready\r\n");
    while (!peer_line(p, line, sizeof(line))) {
        if (!strcmp(line, "EHLO ciukios")) peer_send(p, "250-smtp.test\r\n250-AUTH LOGIN PLAIN\r\n250 8BITMIME\r\n");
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
    puts("PASS smtp");
}

/* ---- NNTP ---- */
static void nntp_script(struct peer *p)
{
    char line[512]; int authed = 0; peer_send(p, "200 news ready\r\n");
    while (!peer_line(p, line, sizeof(line))) {
        if (!strcmp(line, "LIST")) peer_send(p, "215 groups\r\ncomp.os.misc 10 1 y\r\nalt.test 5 1 y\r\nit.comp.retrocomputing 3 1 y\r\n.\r\n");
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
    /* Import into the shared address book (Find People's store), duplicates skipped, then export and import again. */
    char book_dir[600], path[700]; snprintf(book_dir, sizeof(book_dir), "%s/book", root); CHECK(!mkdir(book_dir, 0700));
    snprintf(path, sizeof(path), "%s/old.wab", root); FILE *f = fopen(path, "wb"); CHECK(f && fwrite(b.d, 1, b.n, f) == b.n && !fclose(f));
    CHECK(wab_import_file(book_dir, path, &skipped) == 2 && skipped == 2);
    CHECK(!wab_import_file(book_dir, path, &skipped) && skipped == 4);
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

int main(int argc, char **argv)
{
    CHECK(argc == 2 && strlen(argv[1]) < 400); snprintf(root, sizeof(root), "%s", argv[1]);
    test_mime(); test_store(); test_pop3(); test_smtp(); test_nntp(); test_wab(); test_ldap();
    puts("PASS mail-news");
    return 0;
}
