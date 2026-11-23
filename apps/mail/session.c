/* SPDX-License-Identifier: MIT
 * POP3 (RFC 1939), SMTP (RFC 5321, AUTH RFC 4954 with LOGIN, PLAIN
 * RFC 4616 and CRAM-MD5 RFC 2195) and NNTP (RFC 3977, XOVER RFC 2980,
 * AUTHINFO RFC 4643) sessions of Mail and News (NW-9). HMAC-MD5 comes
 * from the pinned BearSSL the TLS port already links (br_hmac, RFC 2104). */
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

#include "conn.h"
#include <bearssl_hash.h>
#include <bearssl_hmac.h>

/* ---- POP3 ---- */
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
static int pop_ok(struct conn *c) { int e = mail_conn_line(c); if (e) return e; if (!strncmp(c->line, "+OK", 3)) return 0; mail_remember_error(c); return !strncmp(c->line, "-ERR", 4) ? -EACCES : -EPROTO; }
static int pop_cmd(struct conn *c, const char *fmt, const char *arg) { int e = mail_sendf(c, fmt, arg); return e ? e : pop_ok(c); }
static void hex(const unsigned char *in, size_t n, char *out) { for (size_t i = 0; i < n; i++) { out[2 * i] = "0123456789abcdef"[in[i] >> 4]; out[2 * i + 1] = "0123456789abcdef"[in[i] & 15]; } out[2 * n] = 0; }
/* RFC 1939 section 7: the greeting's msg-id timestamp "<...@...>", or 0. */
int pop3_apop_timestamp(const char *greeting, char *out, size_t cap)
{
    const char *open = strchr(greeting, '<'), *close = open ? strchr(open, '>') : NULL;
    if (!open || !close || !memchr(open, '@', (size_t)(close - open)) || (size_t)(close - open) + 2 > cap) return 0;
    for (const char *p = open; p <= close; p++) if ((unsigned char)*p <= ' ' || (unsigned char)*p > '~') return 0;
    memcpy(out, open, (size_t)(close - open) + 1); out[close - open + 1] = 0; return 1;
}
/* RFC 1939 section 7: "name digest", digest = lower-case hex MD5(timestamp secret). */
int pop3_apop_digest(const char *timestamp, const char *password, char out[33])
{
    br_md5_context md5; unsigned char sum[16];
    br_md5_init(&md5); br_md5_update(&md5, timestamp, strlen(timestamp)); br_md5_update(&md5, password, strlen(password)); br_md5_out(&md5, sum);
    hex(sum, 16, out); mail_erase(&md5, sizeof(md5)); mail_erase(sum, sizeof(sum)); return 0;
}
/* fx-mail round 2: RFC 5034 AUTH CRAM-MD5 when CAPA lists "SASL ... CRAM-MD5",
 * else APOP when the greeting carries a timestamp, both only without TLS
 * (decision D3, as SMTP); inside TLS, or after the server refused the secure
 * mechanism (the server may keep only a hash of the password), USER/PASS.
 * Thunderbird's POP3 code likewise marks a refused method failed and tries the
 * next one. Returns 0, -EPERM for refused credentials, or -errno. */
static int pop_login(struct conn *c, const struct mail_account *a, const char *password, const char *greeting, const char *capa)
{
    const char *pw = password ? password : ""; int e = -EACCES, tried = 0;
    char *work = calloc(1, 1024); if (!work) return -ENOMEM;
    if (!c->tls || a->spa) {                                     /* round 3 (D6): with SPA also inside TLS */
        char stamp[256];
        int cram = 0;
        for (const char *p = capa; *p;) {
            if (!strncasecmp(p, "SASL ", 5)) for (const char *q = p + 5; *q && *q != '\n';) {
                while (*q == ' ') q++;
                size_t n = strcspn(q, " \n"); if (n == 8 && !strncasecmp(q, "CRAM-MD5", 8)) cram = 1; q += n;
            }
            const char *nl = strchr(p, '\n'); if (!nl) break; p = nl + 1;
        }
        if (cram && strlen(a->user) < 256 && strlen(pw) < 256) {
            tried = 1;
            e = mail_sendf(c, "AUTH CRAM-MD5");   /* l10n-ignore: protocol or interchange text */
            if (!e) e = mail_conn_line(c);
            if (!e && !strncmp(c->line, "+ ", 2)) {
                e = smtp_cram_md5(a->user, pw, c->line + 2, work, 300);
                if (!e) { b64((const unsigned char *)work, strlen(work), work + 300); e = mail_sendf(c, "%s", work + 300); if (!e) e = pop_ok(c); }
            } else if (!e) { if (strncmp(c->line, "-ERR", 4)) e = -EPROTO; else { mail_remember_error(c); e = -EACCES; } }
        } else if (pop3_apop_timestamp(greeting, stamp, sizeof(stamp)) && strlen(a->user) < 256) {
            tried = 1;
            char digest[33]; pop3_apop_digest(stamp, pw, digest);
            snprintf(work, 1024, "%s %s", a->user, digest); mail_erase(digest, sizeof(digest));
            e = pop_cmd(c, "APOP %s", work);   /* l10n-ignore: protocol or interchange text */
        }
    }
    if (a->spa && !tried) { snprintf(c->net->error, sizeof(c->net->error), "AUTH CRAM-MD5, APOP"); e = -EOPNOTSUPP; }   /* l10n-ignore: protocol names */
    else if (a->spa) { if (e == -EACCES) e = -EPERM; }           /* round 3 (D6): never the password itself after a refusal */
    else if (e == -EACCES) {                                     /* no secure mechanism, inside TLS, or refused: USER/PASS */
        e = pop_cmd(c, "USER %s", a->user);   /* l10n-ignore: protocol or interchange text */
        if (!e) e = pop_cmd(c, "PASS %s", pw);   /* l10n-ignore: protocol or interchange text */
    }
    mail_erase(work, 1024); free(work);
    return e == -EACCES ? -EPERM : e;
}
struct pop_entry { unsigned number; char uidl[72]; };
int pop3_receive(struct mail_net *net, const struct mail_store *s, const struct mail_account *a, const char *password, struct mail_result *r)
{
    struct conn *c = malloc(sizeof(*c)); if (!c) return -ENOMEM;
    int e = mail_conn_open(c, net, a->server, a->port, a->security);
    struct pop_entry *list = NULL; unsigned count = 0; struct mail_buf b = {0};
    char greeting[256] = "", *capa = calloc(1, 1024); if (!capa && !e) e = -ENOMEM;
    if (!e) { e = pop_ok(c); snprintf(greeting, sizeof(greeting), "%s", c->line); }
    if (!e && a->security == MAIL_SECURITY_STARTTLS) {            /* RFC 2595 section 4: STLS before USER/PASS */
        e = mail_sendf(c, "STLS"); if (!e) e = pop_ok(c);   /* l10n-ignore: protocol or interchange text */
        if (e == -EACCES) e = -EOPNOTSUPP;
        if (!e) e = mail_conn_starttls(c);
    }
    if (!e) {                                                    /* RFC 2449 CAPA; a server without it answers -ERR */
        e = mail_sendf(c, "CAPA"); if (!e) e = pop_ok(c);   /* l10n-ignore: protocol or interchange text */
        if (e == -EACCES) { e = 0; net->error[0] = 0; }
        else for (size_t used = 0; !e;) {
            if ((e = mail_conn_line(c)) || !strcmp(c->line, ".")) break;
            size_t n = strlen(c->line); if (used + n + 2 < 1024) { memcpy(capa + used, c->line, n); used += n; capa[used++] = '\n'; capa[used] = 0; }
        }
    }
    if (!e) e = pop_login(c, a, password, greeting, capa);
    free(capa);
    int uidl = 1;
    if (!e) { e = mail_sendf(c, "UIDL"); if (!e) { e = pop_ok(c); if (e == -EACCES) { uidl = 0; e = mail_sendf(c, "LIST"); if (!e) e = pop_ok(c); } } }
    if (!e) {
        size_t cap = 0;
        for (;;) {
            if ((e = mail_conn_line(c))) break;
            if (!strcmp(c->line, ".")) break;
            if (count == cap) { cap = cap ? cap * 2 : 64; if (cap > 65536) { e = -EFBIG; break; } struct pop_entry *n = realloc(list, cap * sizeof(*n)); if (!n) { e = -ENOMEM; break; } list = n; }
            struct pop_entry *p = &list[count]; char id[80] = ""; unsigned number;
            if (sscanf(c->line, "%u %79s", &number, id) < 1 || !number) { e = -EPROTO; break; }
            p->number = number; snprintf(p->uidl, sizeof(p->uidl), "%s", uidl ? id : ""); count++;
        }
    }
    for (unsigned i = 0; !e && i < count; i++) {
        mail_progress(net, i, count);
        if (list[i].uidl[0] && store_uidl_seen(s, a->id, list[i].uidl)) { r->skipped++; continue; }
        char number[16]; snprintf(number, sizeof(number), "%u", list[i].number);
        b.used = 0;
        if ((e = pop_cmd(c, "RETR %s", number)) || (e = mail_read_block(c, &b))) break;   /* l10n-ignore: protocol or interchange text */
        char file[24] = "";
        if ((e = store_add(s, mail_standard_folders[MAIL_INBOX], b.data ? b.data : "", b.used, 0, file))) break;
        if (list[i].uidl[0] && (e = store_uidl_add(s, a->id, list[i].uidl))) break;
        r->received++;
        /* Deletion only takes effect at QUIT (RFC 1939 UPDATE state), after the copy is safely stored. */
        if (!a->leave_on_server && (e = pop_cmd(c, "DELE %s", number))) break;   /* l10n-ignore: protocol or interchange text */
    }
    if (!e) { mail_progress(net, count, count); e = pop_cmd(c, "QUIT", NULL); }
    if (b.data) mail_erase(b.data, b.cap);
    free(b.data); free(list); mail_conn_close(c); free(c); return e;
}

/* ---- SMTP ---- */
static int smtp_reply(struct conn *c, char *ehlo, size_t cap)
{
    unsigned code = 0;
    for (unsigned lines = 0; lines < 128; lines++) {
        int e = mail_conn_line(c); if (e) return e;
        size_t n = strlen(c->line);
        if (n < 3 || c->line[0] < '2' || c->line[0] > '5' || c->line[1] < '0' || c->line[1] > '9' || c->line[2] < '0' || c->line[2] > '9' || (n > 3 && c->line[3] != ' ' && c->line[3] != '-')) return -EPROTO;
        unsigned v = (unsigned)atoi(c->line); if (code && v != code) return -EPROTO; code = v;
        if (ehlo && n > 4) { size_t used = strlen(ehlo); snprintf(ehlo + used, cap - used, "%s\n", c->line + 4); }
        if (n == 3 || c->line[3] == ' ') { if (code >= 400) mail_remember_error(c); return (int)code; }
    }
    return -EPROTO;
}
static int smtp_has(const char *capabilities, const char *keyword)
{
    size_t n = strlen(keyword);
    for (const char *p = capabilities; *p;) {
        if (!strncasecmp(p, keyword, n) && (p[n] == '\n' || p[n] == ' ' || !p[n])) return 1;
        const char *nl = strchr(p, '\n'); if (!nl) break; p = nl + 1;
    }
    return 0;
}
static int smtp_expect(struct conn *c, int want) { int r = smtp_reply(c, NULL, 0); return r < 0 ? r : r == want ? 0 : r >= 500 ? -EACCES : r >= 400 ? -EAGAIN : -EPROTO; }
/* The mechanism used for an advertised AUTH list (fx-mail). In clear text
 * CRAM-MD5 goes first because it never reveals the password (RFC 2195
 * section 1); inside TLS PLAIN goes first, because CRAM-MD5 needs a
 * plaintext-equivalent secret on the server and is often advertised for
 * accounts whose stored password is only a hash. LOGIN is the last resort. */
enum { SMTP_AUTH_NONE, SMTP_AUTH_PLAIN, SMTP_AUTH_LOGIN, SMTP_AUTH_CRAM_MD5 };
int smtp_auth_choice(const char *methods, int encrypted)
{
    int plain = 0, login = 0, cram = 0;
    for (const char *p = methods; *p;) {
        while (*p == ' ' || *p == '\t') p++;
        size_t n = strcspn(p, " \t\r\n");
        if (n == 5 && !strncasecmp(p, "PLAIN", 5)) plain = 1;
        if (n == 5 && !strncasecmp(p, "LOGIN", 5)) login = 1;
        if (n == 8 && !strncasecmp(p, "CRAM-MD5", 8)) cram = 1;
        p += n; if (*p == '\r' || *p == '\n') break;
    }
    if (cram && !encrypted) return SMTP_AUTH_CRAM_MD5;
    return plain ? SMTP_AUTH_PLAIN : login ? SMTP_AUTH_LOGIN : cram ? SMTP_AUTH_CRAM_MD5 : SMTP_AUTH_NONE;
}
/* RFC 2195 section 2: user SP lower-case hex HMAC-MD5(password, challenge),
 * the challenge being the base64-decoded text of the 334 reply. */
int smtp_cram_md5(const char *user, const char *password, const char *challenge64, char *out, size_t cap)
{
    size_t n = strlen(challenge64), ul = strlen(user);
    unsigned char *challenge = malloc(n * 3 / 4 + 4), mac[16];
    if (!challenge) return -ENOMEM;
    size_t cn = mime_base64_decode(challenge64, n, challenge);
    br_hmac_key_context kc; br_hmac_context hc;
    br_hmac_key_init(&kc, &br_md5_vtable, password, strlen(password));
    br_hmac_init(&hc, &kc, 0); br_hmac_update(&hc, challenge, cn); br_hmac_out(&hc, mac);
    mail_erase(challenge, n * 3 / 4 + 4); free(challenge);
    if (ul + 1 + 32 + 1 > cap) { mail_erase(mac, sizeof(mac)); mail_erase(&kc, sizeof(kc)); mail_erase(&hc, sizeof(hc)); return -E2BIG; }
    memcpy(out, user, ul); out[ul] = ' ';
    for (int i = 0; i < 16; i++) { out[ul + 1 + 2 * i] = "0123456789abcdef"[mac[i] >> 4]; out[ul + 2 + 2 * i] = "0123456789abcdef"[mac[i] & 15]; }
    out[ul + 33] = 0;
    mail_erase(mac, sizeof(mac)); mail_erase(&kc, sizeof(kc)); mail_erase(&hc, sizeof(hc));
    return 0;
}
static int smtp_auth(struct conn *c, const char *capabilities, const char *user, const char *password, int spa)
{
    const char *auth = NULL;
    for (const char *p = capabilities; *p;) {
        if (!strncasecmp(p, "AUTH", 4) && (p[4] == ' ' || p[4] == '=')) { auth = p + 5; break; }
        const char *nl = strchr(p, '\n'); if (!nl) break; p = nl + 1;
    }
    if (!auth) { snprintf(c->net->error, sizeof(c->net->error), "AUTH"); return -EOPNOTSUPP; }
    int method = smtp_auth_choice(auth, c->tls != NULL);
    /* round 3 (D6): Secure Password Authentication sends no password, even inside TLS. */
    if (spa && smtp_auth_choice(auth, 0) != SMTP_AUTH_CRAM_MD5) { snprintf(c->net->error, sizeof(c->net->error), "AUTH CRAM-MD5"); return -EOPNOTSUPP; }   /* l10n-ignore: protocol names */
    if (spa) method = SMTP_AUTH_CRAM_MD5;
    char *raw = calloc(1, 520), *enc = calloc(1, 704); int e = raw && enc ? 0 : -ENOMEM;
    size_t ul = strlen(user), pl = strlen(password);
    if (!e && (ul > 255 || pl > 255)) e = -E2BIG;
    if (!e && method == SMTP_AUTH_CRAM_MD5) {
        e = mail_sendf(c, "AUTH CRAM-MD5"); if (!e) e = smtp_expect(c, 334);   /* l10n-ignore: protocol or interchange text */
        if (!e && strlen(c->line) > 4) e = smtp_cram_md5(user, password, c->line + 4, raw, 520);
        else if (!e) e = -EPROTO;
        if (!e) { b64((const unsigned char *)raw, strlen(raw), enc); e = mail_sendf(c, "%s", enc); if (!e) e = smtp_expect(c, 235); }
        /* fx-mail round 2: a refused CRAM-MD5 (the server may keep only a hash
         * of the password) falls back to the plaintext mechanism it offers. */
        if (e == -EACCES && !spa && (method = smtp_auth_choice(auth, 1)) != SMTP_AUTH_CRAM_MD5) e = 0;
    }
    if (!e && method == SMTP_AUTH_PLAIN) {
        raw[0] = 0; memcpy(raw + 1, user, ul); raw[ul + 1] = 0; memcpy(raw + ul + 2, password, pl);
        b64((unsigned char *)raw, ul + pl + 2, enc);
        e = mail_sendf(c, "AUTH PLAIN %s", enc); if (!e) e = smtp_expect(c, 235);   /* l10n-ignore: protocol or interchange text */
    } else if (!e && method == SMTP_AUTH_LOGIN) {
        e = mail_sendf(c, "AUTH LOGIN"); if (!e) e = smtp_expect(c, 334);   /* l10n-ignore: protocol or interchange text */
        if (!e) { b64((const unsigned char *)user, ul, enc); e = mail_sendf(c, "%s", enc); if (!e) e = smtp_expect(c, 334); }
        if (!e) { b64((const unsigned char *)password, pl, enc); e = mail_sendf(c, "%s", enc); if (!e) e = smtp_expect(c, 235); }
    } else if (!e && method == SMTP_AUTH_NONE) e = -EOPNOTSUPP;
    if (raw) mail_erase(raw, 520); if (enc) mail_erase(enc, 704);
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
    if (!e) e = mail_sendf(c, "MAIL FROM:<%s>", a->email);   /* l10n-ignore: protocol or interchange text */
    if (!e) e = smtp_expect(c, 250);
    for (int i = 0; !e && i < count; i++) {
        if (strpbrk(rcpt[i], "<> \t")) { e = -EINVAL; break; }
        e = mail_sendf(c, "RCPT TO:<%s>", rcpt[i]);   /* l10n-ignore: protocol or interchange text */
        if (!e) { int r = smtp_reply(c, NULL, 0); e = r < 0 ? r : r == 250 || r == 251 ? 0 : r >= 500 ? -EACCES : -EAGAIN; }
    }
    if (!e) e = mail_sendf(c, "DATA");
    if (!e) e = smtp_expect(c, 354);
    if (!e) {
        size_t len = mime_strip_bcc(m, n);                 /* Bcc recipients stay hidden (RFC 5322 3.6.3) */
        e = mail_send_block(c, m, len);
        if (!e) { int r = smtp_reply(c, NULL, 0); if (r < 0) { *uncertain = 1; e = r; } else e = r == 250 ? 0 : r >= 500 ? -EACCES : -EAGAIN; }
        else *uncertain = 1;                               /* part of the data may have reached the server */
    } else if (e == -EACCES || e == -EAGAIN) { int r = mail_sendf(c, "RSET"); if (!r) (void)smtp_expect(c, 250); }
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
    e = mail_conn_open(c, net, a->smtp, a->smtp_port, a->smtp_security);
    if (!e) e = smtp_expect(c, 220);
    for (int round = 0; !e && round < 2; round++) {
        caps[0] = 0;
        e = mail_sendf(c, "EHLO ciukios");   /* l10n-ignore: protocol or interchange text */
        int code = e ? e : smtp_reply(c, caps, 2048);
        if (code == 500 || code == 502) { if (a->smtp_auth) e = -EOPNOTSUPP; else { e = mail_sendf(c, "HELO ciukios"); if (!e) e = smtp_expect(c, 250); } }   /* l10n-ignore: protocol or interchange text */
        else e = code < 0 ? code : code == 250 ? 0 : -EPROTO;
        if (e || round || a->smtp_security != MAIL_SECURITY_STARTTLS) break;
        /* RFC 3207: STARTTLS only when the EHLO reply offers it, then EHLO again
         * on the protected connection and forget the first capability list. */
        if (!smtp_has(caps, "STARTTLS")) { snprintf(net->error, sizeof(net->error), "STARTTLS"); e = -EOPNOTSUPP; break; }   /* l10n-ignore: protocol or interchange text */
        e = mail_sendf(c, "STARTTLS"); if (!e) e = smtp_expect(c, 220);   /* l10n-ignore: protocol or interchange text */
        if (!e) e = mail_conn_starttls(c);
    }
    if (!e && a->smtp_auth) e = smtp_auth(c, caps, a->user, password ? password : "", a->spa);
    unsigned done = 0;
    for (unsigned i = 0; !e && i < count; i++) {
        if (list[i].flags & MAIL_FLAG_UNCERTAIN) continue;
        mail_progress(net, done++, pending);
        char *m; size_t n; if ((e = store_read(s, outbox, list[i].file, &m, &n))) break;
        int uncertain = 0;
        e = smtp_one(c, a, m, n, &uncertain); free(m);
        if (uncertain) { (void)store_set_flags(s, outbox, list[i].file, list[i].flags | MAIL_FLAG_UNCERTAIN); r->uncertain++; break; }
        if (e) break;
        r->sent++;
        /* round 4: an IMAP account also keeps the copy on the server (imap.c upload_sent). */
        if (a->imap && (e = store_set_flags(s, outbox, list[i].file, list[i].flags | MAIL_FLAG_UPLOAD))) break;
        if ((e = store_move(s, outbox, list[i].file, mail_standard_folders[MAIL_SENT]))) break;
    }
    if (!e) { mail_progress(net, pending, pending); e = mail_sendf(c, "QUIT"); if (!e) e = smtp_expect(c, 221); }
    mail_conn_close(c); free(c); free(caps); free(list); return e;
}

/* ---- NNTP ---- */
static int nntp_code(struct conn *c)
{
    int e = mail_conn_line(c); if (e) return e;
    if (strlen(c->line) < 3 || c->line[0] < '1' || c->line[0] > '5') return -EPROTO;
    int code = atoi(c->line); if (code >= 400) mail_remember_error(c); return code;
}
static int nntp_login(struct conn *c, const struct mail_account *a, const char *password)
{
    int e = mail_sendf(c, "AUTHINFO USER %s", a->user); int code = e ? e : nntp_code(c);   /* l10n-ignore: protocol or interchange text */
    if (code == 381) { e = mail_sendf(c, "AUTHINFO PASS %s", password ? password : ""); code = e ? e : nntp_code(c); }   /* l10n-ignore: protocol or interchange text */
    return code < 0 ? code : code == 281 ? 0 : -EPERM;
}
/* A command with one retry after authenticating on 480 (RFC 4643 2.2). */
static int nntp_cmd(struct conn *c, const struct mail_account *a, const char *password, const char *fmt, const char *arg)
{
    int e = mail_sendf(c, fmt, arg); int code = e ? e : nntp_code(c);
    if (code == 480 && a->user[0]) { if ((e = nntp_login(c, a, password))) return e; e = mail_sendf(c, fmt, arg); code = e ? e : nntp_code(c); }
    return code;
}
static int nntp_open(struct conn *c, struct mail_net *net, const struct mail_account *a, const char *password)
{
    int e = mail_conn_open(c, net, a->server, a->port, a->security); if (e) return e;
    int code = nntp_code(c); if (code < 0) return code;
    if (code != 200 && code != 201) return -ECONNREFUSED;
    if (a->security == MAIL_SECURITY_STARTTLS) {                  /* RFC 4642: 382 continue with TLS negotiation */
        e = mail_sendf(c, "STARTTLS"); code = e ? e : nntp_code(c);   /* l10n-ignore: protocol or interchange text */
        if (code < 0) return code;
        if (code != 382) { snprintf(net->error, sizeof(net->error), "%s", code == 580 ? c->line : "STARTTLS"); return -EOPNOTSUPP; }   /* l10n-ignore: protocol or interchange text */
        if ((e = mail_conn_starttls(c))) return e;
    }
    if (a->news_auth) return nntp_login(c, a, password);
    return 0;
}
static int nntp_quit(struct conn *c) { int e = mail_sendf(c, "QUIT"); int code = e ? e : nntp_code(c); return code < 0 ? code : 0; }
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
    struct mail_buf b = {0}; int e = nntp_open(c, net, a, password); *count = 0;
    if (!e) { int code = nntp_cmd(c, a, password, "LIST%s", ""); e = code < 0 ? code : code == 215 ? 0 : -EACCES; }
    while (!e) {
        if ((e = mail_conn_line(c))) break;
        if (!strcmp(c->line, ".")) break;
        char name[128]; if (sscanf(c->line, "%127s", name) != 1) continue;
        if ((e = mail_put(&b, name, strlen(name))) || (e = mail_put(&b, "\n", 1))) break;
        if (++*count % 500 == 0) mail_progress(net, *count, 0);
    }
    if (!e) e = write_news_file(s, a->id, "groups.txt", b.data ? b.data : "", b.used);
    if (!e) e = nntp_quit(c);
    free(b.data); mail_conn_close(c); free(c); return e;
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
            if ((e = mail_conn_line(c))) break;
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
    mail_conn_close(c); free(c); return e;
}
int nntp_article(struct mail_net *net, const struct mail_store *s, const struct mail_account *a, const char *password, const char *group, unsigned long number)
{
    char folder[200]; snprintf(folder, sizeof(folder), "News/%s/%s", a->id, group);
    if (!store_valid_folder(folder) || !number || number > 99999999ul) return -EINVAL;
    struct conn *c = malloc(sizeof(*c)); if (!c) return -ENOMEM;
    struct mail_buf b = {0}; int e = nntp_open(c, net, a, password);
    if (!e) { int code = nntp_cmd(c, a, password, "GROUP %s", group); e = code < 0 ? code : code == 211 ? 0 : code == 411 ? -ENOENT : -EACCES; }   /* l10n-ignore: protocol or interchange text */
    if (!e) {
        char n[24]; snprintf(n, sizeof(n), "%lu", number);
        int code = nntp_cmd(c, a, password, "ARTICLE %s", n);   /* l10n-ignore: protocol or interchange text */
        e = code < 0 ? code : code == 220 ? 0 : code == 423 || code == 430 ? -ENOENT : -EACCES;
    }
    if (!e) e = mail_read_block(c, &b);
    if (!e) {
        char file24[24], name[24]; snprintf(name, sizeof(name), "%08lu.eml", number);
        unsigned flags = store_flags(s, folder, name) & ~(unsigned)MAIL_FLAG_PARTIAL;
        snprintf(file24, sizeof(file24), "%lu", number);
        e = store_add(s, folder, b.data ? b.data : "", b.used, MAIL_FLAG_NEWS, file24);
        if (!e) e = store_set_flags(s, folder, name, flags);
    }
    if (!e) e = nntp_quit(c);
    free(b.data); mail_conn_close(c); free(c); return e;
}
int nntp_post(struct mail_net *net, const struct mail_account *a, const char *password, const char *article, size_t n)
{
    char groups[256], from[256];
    if (mime_header_raw(article, n, "Newsgroups", groups, sizeof(groups)) || !groups[0] || mime_header_raw(article, n, "From", from, sizeof(from)) == -ENOENT) return -EDESTADDRREQ;
    struct conn *c = malloc(sizeof(*c)); if (!c) return -ENOMEM;
    int e = nntp_open(c, net, a, password), uncertain = 0;
    if (!e) { int code = nntp_cmd(c, a, password, "POST%s", ""); e = code < 0 ? code : code == 340 ? 0 : code == 440 ? -EROFS : -EACCES; }
    if (!e) { e = mail_send_block(c, article, n); uncertain = 1; }
    if (!e) { int code = nntp_code(c); e = code < 0 ? code : code == 240 ? 0 : -EACCES; if (code >= 0) uncertain = 0; }
    if (!e) e = nntp_quit(c);
    mail_conn_close(c); free(c);
    return e && uncertain ? -EINPROGRESS : e;   /* EINPROGRESS: the article may have been posted; never re-post automatically */
}
