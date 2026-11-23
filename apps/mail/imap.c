/* SPDX-License-Identifier: MIT
 * IMAP4rev1 (RFC 3501) client of Mail and News (NW-9), as the IMAP account
 * of Outlook Express 5: the server's mailboxes appear below the account and
 * are cached as local folders "IMAP/<account>/<mailbox>". A synchronization
 * sends local changes first (read and replied marks as \Seen/\Answered,
 * deleted messages as \Deleted followed by EXPUNGE), then takes the server's
 * flag changes and expunges, then downloads the messages whose UID is above
 * the last one cached. A changed UIDVALIDITY discards the cache of that
 * mailbox (RFC 3501 section 2.3.1.1). LOGIN, or AUTHENTICATE PLAIN
 * (RFC 4616) when the server has LOGINDISABLED; AUTHENTICATE CRAM-MD5
 * (RFC 2195) first without TLS (fx-mail round 2); STARTTLS (section 6.2.1) or
 * implicit TLS on port 993 (RFC 8314). imap_idle waits for new mail with
 * IDLE (RFC 2177). */
#include "conn.h"
#include "mime.h"
#include <dirent.h>   /* before ciuki/abi.h, whose DT_* macros the host header would clash with */
#include <errno.h>
#ifdef __CIUKIOS__
#include <ciuki/abi.h>
#endif
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define IMAP_LITERALS 4
#define IMAP_MAILBOXES 64
#define IMAP_STATE_HEADER "CiukiOS IMAP 1"   /* l10n-ignore: on-disk format */
struct resp { char text[4096]; size_t used; char *lit[IMAP_LITERALS]; size_t lit_len[IMAP_LITERALS]; unsigned lits; };
struct imap { struct conn c; unsigned tag; char caps[512]; unsigned long exists, uidvalidity; struct resp r; const char *literal; size_t literal_len;
               const char *cram_user, *cram_password; };          /* fx-mail round 2: AUTHENTICATE CRAM-MD5 answers the server's challenge */
typedef int (*untagged_fn)(struct imap *, void *ctx);

static void resp_clear(struct resp *r)
{
    for (unsigned i = 0; i < r->lits; i++) { if (r->lit[i]) { mail_erase(r->lit[i], r->lit_len[i]); free(r->lit[i]); } r->lit[i] = NULL; }
    r->lits = 0; r->used = 0; r->text[0] = 0;
}
/* One response: its lines joined, each literal {n} kept apart in order. A
 * literal larger than a message or beyond IMAP_LITERALS is read and dropped
 * (its pointer stays NULL). */
static int read_response(struct imap *m)
{
    struct resp *r = &m->r; resp_clear(r);
    for (;;) {
        int e = mail_conn_line(&m->c); if (e) return e;
        size_t n = strlen(m->c.line);
        if (r->used + n + 1 >= sizeof(r->text)) return -EMSGSIZE;
        memcpy(r->text + r->used, m->c.line, n + 1); r->used += n;
        if (!n || m->c.line[n - 1] != '}') return 0;
        char *open = strrchr(m->c.line, '{'); if (!open) return 0;
        char *end; unsigned long size = strtoul(open + 1, &end, 10);
        if (end == open + 1 || *end != '}') return 0;
        if (size > MIME_MESSAGE_MAX || r->lits == IMAP_LITERALS) {
            char sink[512];
            for (unsigned long left = size; left;) { size_t k = left < sizeof(sink) ? left : sizeof(sink); if ((e = mail_conn_bytes(&m->c, sink, k))) return e; left -= k; }
            if (r->lits < IMAP_LITERALS) { r->lit[r->lits] = NULL; r->lit_len[r->lits++] = 0; }
            continue;
        }
        char *data = malloc(size + 1); if (!data) return -ENOMEM;
        if ((e = mail_conn_bytes(&m->c, data, size))) { free(data); return e; }
        data[size] = 0; r->lit[r->lits] = data; r->lit_len[r->lits++] = size;
    }
}
/* ---- tokens of a response ---- */
enum token { T_END, T_OPEN, T_CLOSE, T_ATOM, T_STRING, T_LITERAL };
struct cursor { struct imap *m; const char *p; unsigned lit; };
/* out receives atoms and strings (truncated to cap); a literal gives *data. */
static enum token next(struct cursor *c, char *out, size_t cap, const char **data, size_t *length)
{
    while (*c->p == ' ') c->p++;
    if (out && cap) out[0] = 0;
    if (data) *data = NULL;
    if (length) *length = 0;
    char ch = *c->p; size_t o = 0;
    if (!ch) return T_END;
    if (ch == '(') { c->p++; return T_OPEN; }
    if (ch == ')') { c->p++; return T_CLOSE; }
    if (ch == '"') {
        for (c->p++; *c->p && *c->p != '"'; c->p++) {
            if (*c->p == '\\' && c->p[1]) c->p++;
            if (out && o + 1 < cap) out[o++] = *c->p;
        }
        if (*c->p == '"') c->p++;
        if (out && cap) out[o] = 0;
        return T_STRING;
    }
    if (ch == '{') {
        const char *close = strchr(c->p, '}'); c->p = close ? close + 1 : c->p + strlen(c->p);
        unsigned k = c->lit++;
        if (k < c->m->r.lits && c->m->r.lit[k]) {
            if (data) *data = c->m->r.lit[k];
            if (length) *length = c->m->r.lit_len[k];
            if (out && cap) snprintf(out, cap, "%s", c->m->r.lit[k]);
        }
        return T_LITERAL;
    }
    int bracket = 0;
    for (; *c->p; c->p++) {
        if (*c->p == '[') bracket++;
        else if (*c->p == ']' && bracket) bracket--;
        else if (!bracket && (*c->p == ' ' || *c->p == '(' || *c->p == ')')) break;
        if (out && o + 1 < cap) out[o++] = *c->p;
    }
    if (out && cap) out[o] = 0;
    return T_ATOM;
}
/* Skips one value: an atom, string, literal or parenthesized list. */
static void skip_value(struct cursor *c, enum token t)
{
    if (t != T_OPEN) return;
    for (int depth = 1; depth;) { t = next(c, NULL, 0, NULL, NULL); if (t == T_END) return; depth += t == T_OPEN ? 1 : t == T_CLOSE ? -1 : 0; }
}
/* ---- commands ---- */
static void quote(const char *in, char *out, size_t cap)
{
    size_t o = 0; if (cap < 3) { if (cap) out[0] = 0; return; }
    out[o++] = '"';
    for (; *in && o + 3 < cap; in++) { if (*in == '"' || *in == '\\') out[o++] = '\\'; out[o++] = *in; }
    out[o++] = '"'; out[o] = 0;
}
static int quotable(const char *s) { for (; *s; s++) if ((unsigned char)*s < 32 || (unsigned char)*s > 126) return 0; return 1; }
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
/* Sends "a<n> <command>" and reads to its tagged reply. Untagged lines go to
 * fn; a continuation request is answered once with `more` (AUTHENTICATE). */
static int run(struct imap *m, untagged_fn fn, void *ctx, const char *more, const char *fmt, ...)
{
    char command[600], tag[16]; va_list ap; va_start(ap, fmt); int n = vsnprintf(command, sizeof(command), fmt, ap); va_end(ap);
    snprintf(tag, sizeof(tag), "a%u", ++m->tag);
    int e = n < 0 || (size_t)n >= sizeof(command) ? -E2BIG : mail_sendf(&m->c, "%s %s", tag, command);
    mail_erase(command, sizeof(command));
    size_t tl = strlen(tag);
    while (!e) {
        if ((e = read_response(m))) break;
        const char *t = m->r.text;
        if (!strncmp(t, tag, tl) && t[tl] == ' ') {
            t += tl + 1;
            if (!strncasecmp(t, "OK", 2)) e = 0;
            else { mail_remember_error(&m->c); e = !strncasecmp(t, "NO", 2) ? -EACCES : -EPROTO; }
            resp_clear(&m->r); return e;
        }
        if (t[0] == '+') {
            if (m->literal) {                                           /* APPEND: the message octets, then the end of the command */
                e = mail_conn_send(&m->c, m->literal, m->literal_len); if (!e) e = mail_conn_send(&m->c, "\r\n", 2);
                m->literal = NULL; resp_clear(&m->r); continue;
            }
            if (m->cram_user) {                                         /* RFC 2195: "+ base64(challenge)" -> base64("user hexdigest") */
                char *raw = calloc(1, 1024); if (!raw) { e = -ENOMEM; break; }
                e = smtp_cram_md5(m->cram_user, m->cram_password, t[1] == ' ' ? t + 2 : t + 1, raw, 300);
                if (!e) { b64((const unsigned char *)raw, strlen(raw), raw + 300); e = mail_sendf(&m->c, "%s", raw + 300); }
                mail_erase(raw, 1024); free(raw); m->cram_user = m->cram_password = NULL; resp_clear(&m->r); continue;
            }
            if (!more) { e = -EPROTO; break; }
            e = mail_sendf(&m->c, "%s", more); more = NULL; continue;
        }
        if (strncmp(t, "* ", 2)) { e = -EPROTO; break; }
        if (!strncasecmp(t + 2, "BYE", 3)) { mail_remember_error(&m->c); e = -ECONNRESET; break; }
        if (!strncasecmp(t + 2, "CAPABILITY ", 11)) snprintf(m->caps, sizeof(m->caps), " %s ", t + 13);
        unsigned long v;
        if (sscanf(t + 2, "%lu", &v) == 1 && strstr(t, " EXISTS")) m->exists = v;
        if (sscanf(t + 2, "%lu", &v) == 1 && strstr(t, " EXPUNGE") && m->exists) m->exists--;
        if (!strncasecmp(t + 2, "OK [UIDVALIDITY ", 16)) m->uidvalidity = strtoul(t + 18, NULL, 10);
        if (fn && (e = fn(m, ctx)) > 0) e = 0;
    }
    resp_clear(&m->r); return e;
}
static int has_cap(struct imap *m, const char *cap)
{
    char k[64]; snprintf(k, sizeof(k), " %s ", cap); size_t n = strlen(k);
    for (const char *p = m->caps; *p; p++) if (!strncasecmp(p, k, n)) return 1;
    return 0;
}
static int imap_open(struct imap *m, struct mail_net *net, const struct mail_account *a, const char *password)
{
    int e = mail_conn_open(&m->c, net, a->server, a->port, a->security); if (e) return e;
    if ((e = read_response(m))) return e;
    int preauth = !strncasecmp(m->r.text, "* PREAUTH", 9);
    if (strncasecmp(m->r.text, "* OK", 4) && !preauth) { mail_remember_error(&m->c); return -ECONNREFUSED; }
    if (a->security == MAIL_SECURITY_STARTTLS) {
        if (preauth) return -EPROTO;                                  /* no STARTTLS in the authenticated state */
        if ((e = run(m, NULL, NULL, NULL, "STARTTLS"))) return e == -EACCES || e == -EPROTO ? -EOPNOTSUPP : e;   /* l10n-ignore: protocol or interchange text */
        if ((e = mail_conn_starttls(&m->c))) return e;
    }
    m->caps[0] = 0;
    if ((e = run(m, NULL, NULL, NULL, "CAPABILITY"))) return e;   /* l10n-ignore: protocol or interchange text */
    if (!has_cap(m, "IMAP4rev1")) { snprintf(net->error, sizeof(net->error), "IMAP4rev1"); return -EOPNOTSUPP; }   /* l10n-ignore: protocol or interchange text */
    if (preauth) return 0;
    const char *pw = password ? password : "";
    /* fx-mail round 2 (decision D3): AUTHENTICATE CRAM-MD5 (RFC 3501 6.2.2,
     * RFC 2195) first on a connection without TLS when the server lists
     * AUTH=CRAM-MD5; LOGIN or AUTHENTICATE PLAIN inside TLS, and after a
     * refusal (the server may keep only a hash of the password), as
     * Thunderbird's IMAP code marks a failed method and tries the next one.
     * With LOGINDISABLED and no AUTH=PLAIN, CRAM-MD5 is also the TLS choice. */
    int cram = has_cap(m, "AUTH=CRAM-MD5") && strlen(a->user) < 256 && strlen(pw) < 256;
    int plain_ok = !has_cap(m, "LOGINDISABLED") || has_cap(m, "AUTH=PLAIN");
    if (a->spa && !cram) { snprintf(net->error, sizeof(net->error), "AUTH=CRAM-MD5"); return -EOPNOTSUPP; }   /* l10n-ignore: protocol names */
    if (a->spa) plain_ok = 0;                                         /* round 3 (D6): CRAM-MD5 only, no fallback */
    if (cram && (!m->c.tls || !plain_ok)) {
        m->cram_user = a->user; m->cram_password = pw;
        e = run(m, NULL, NULL, NULL, "AUTHENTICATE CRAM-MD5");   /* l10n-ignore: protocol or interchange text */
        m->cram_user = m->cram_password = NULL;
        if (e != -EACCES || !plain_ok) return e == -EACCES ? -EPERM : e;
    }
    if (has_cap(m, "LOGINDISABLED") || !quotable(a->user) || !quotable(pw)) {
        if (!has_cap(m, "AUTH=PLAIN")) { snprintf(net->error, sizeof(net->error), "LOGINDISABLED"); return -EOPNOTSUPP; }   /* l10n-ignore: protocol or interchange text */
        size_t ul = strlen(a->user), pl = strlen(pw); if (ul > 255 || pl > 255) return -E2BIG;
        unsigned char *raw = calloc(1, 520); char *enc = calloc(1, 704);
        if (!raw || !enc) { free(raw); free(enc); return -ENOMEM; }
        memcpy(raw + 1, a->user, ul); memcpy(raw + ul + 2, pw, pl); b64(raw, ul + pl + 2, enc);
        e = run(m, NULL, NULL, enc, "AUTHENTICATE PLAIN");   /* l10n-ignore: protocol or interchange text */
        mail_erase(raw, 520); mail_erase(enc, 704); free(raw); free(enc);
    } else {
        char *user = malloc(260), *secret = malloc(520); if (!user || !secret) { free(user); free(secret); return -ENOMEM; }
        quote(a->user, user, 260); quote(pw, secret, 520);
        e = run(m, NULL, NULL, NULL, "LOGIN %s %s", user, secret);   /* l10n-ignore: protocol or interchange text */
        mail_erase(secret, 520); free(user); free(secret);
    }
    return e == -EACCES ? -EPERM : e;
}
static void imap_close(struct imap *m)
{
    if (m->c.fd >= 0 && m->c.net) {                                  /* the BYE of LOGOUT must not replace the reason of a failure */
        char keep[sizeof(m->c.net->error)]; memcpy(keep, m->c.net->error, sizeof(keep));
        (void)run(m, NULL, NULL, NULL, "LOGOUT");   /* l10n-ignore: protocol or interchange text */
        memcpy(m->c.net->error, keep, sizeof(keep));
    }
    resp_clear(&m->r); mail_conn_close(&m->c);
}
/* ---- LIST ---- */
struct list_ctx { char (*names)[128]; unsigned count; int sent; };
static int on_list(struct imap *m, void *arg)
{
    struct list_ctx *l = arg; struct cursor c = {m, m->r.text + 2, 0}; char word[160];
    if (next(&c, word, sizeof(word), NULL, NULL) != T_ATOM || strcasecmp(word, "LIST")) return 0;
    if (next(&c, NULL, 0, NULL, NULL) != T_OPEN) return -EPROTO;
    int selectable = 1; enum token t;
    int sent = 0;
    while ((t = next(&c, word, sizeof(word), NULL, NULL)) == T_ATOM) {
        if (!strcasecmp(word, "\\Noselect") || !strcasecmp(word, "\\NonExistent")) selectable = 0;
        if (!strcasecmp(word, "\\Sent")) sent = 1;                    /* RFC 6154 special use */
    }
    if (t != T_CLOSE) return -EPROTO;
    next(&c, NULL, 0, NULL, NULL);                                  /* hierarchy delimiter: quoted character or NIL */
    t = next(&c, word, sizeof(word), NULL, NULL);
    if ((t != T_ATOM && t != T_STRING && t != T_LITERAL) || !word[0] || strlen(word) >= 128 || !quotable(word)) return 0;
    if (!strcasecmp(word, "INBOX")) strcpy(word, "INBOX");          /* l10n-ignore: RFC 3501 5.1 case-insensitive INBOX */
    for (unsigned i = 0; i < l->count; i++) if (!strcmp(l->names[i], word)) return 0;
    if (selectable && l->count < IMAP_MAILBOXES) { if (sent && l->sent < 0) l->sent = (int)l->count; strcpy(l->names[l->count++], word); }
    return 0;
}
/* ---- the per-mailbox cache state ---- */
struct entry { unsigned long uid; char file[16]; unsigned server; int seen; };
struct state { unsigned long uidvalidity, last; struct entry *e; unsigned count, cap; };
static int state_path(const struct mail_store *s, const char *folder, char *out, size_t cap)
{ char dir[512]; int e = store_ensure_folder(s, folder, dir, sizeof(dir)); if (e) return e; return snprintf(out, cap, "%s/imap.state", dir) >= (int)cap ? -ENAMETOOLONG : 0; }   /* l10n-ignore: on-disk name */
static int state_add(struct state *st, unsigned long uid, const char *file, unsigned server)
{
    if (st->count == st->cap) {
        unsigned cap = st->cap ? st->cap * 2 : 64; if (cap > 1u << 20) return -EFBIG;
        struct entry *n = realloc(st->e, cap * sizeof(*n)); if (!n) return -ENOMEM; st->e = n; st->cap = cap;
    }
    struct entry *x = &st->e[st->count++]; memset(x, 0, sizeof(*x)); x->uid = uid; snprintf(x->file, sizeof(x->file), "%s", file); x->server = server; return 0;
}
static int state_load(const char *path, struct state *st)
{
    memset(st, 0, sizeof(*st));
    FILE *f = fopen(path, "r"); if (!f) return errno == ENOENT ? 0 : -errno;
    char line[160]; int e = 0;
    if (!fgets(line, sizeof(line), f) || sscanf(line, IMAP_STATE_HEADER "\t%lu\t%lu", &st->uidvalidity, &st->last) != 2) e = -EINVAL;
    while (!e && fgets(line, sizeof(line), f)) {
        unsigned long uid; char file[16]; unsigned server;
        if (sscanf(line, "%lu\t%15s\t%u", &uid, file, &server) != 3) { e = -EINVAL; break; }
        e = state_add(st, uid, file, server);
    }
    fclose(f);
    if (e) { free(st->e); memset(st, 0, sizeof(*st)); }
    return e == -EINVAL ? 0 : e;                                   /* a damaged cache state is rebuilt from the server */
}
static int state_save(const char *path, const struct state *st)
{
    char tmp[620]; snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "w"); if (!f) return -errno;
    fprintf(f, IMAP_STATE_HEADER "\t%lu\t%lu\n", st->uidvalidity, st->last);
    for (unsigned i = 0; i < st->count; i++) fprintf(f, "%lu\t%s\t%u\n", st->e[i].uid, st->e[i].file, st->e[i].server);
    int e = fflush(f) || fsync(fileno(f)) ? -errno : 0;
    if (fclose(f) && !e) e = -errno;
    if (!e && rename(tmp, path)) e = -errno;
    if (e) unlink(tmp);
    return e;
}
static unsigned imap_flags(unsigned local) { return (local & MAIL_FLAG_READ ? 1u : 0) | (local & MAIL_FLAG_REPLIED ? 2u : 0); }   /* 1 \Seen, 2 \Answered */
static unsigned local_flags(unsigned server) { return (server & 1 ? MAIL_FLAG_READ : 0) | (server & 2 ? MAIL_FLAG_REPLIED : 0); }
/* ---- FETCH ---- */
struct fetch_ctx { const struct mail_store *s; const char *folder; struct state *st; int download; struct mail_result *r; int error; };
static int on_fetch(struct imap *m, void *arg)
{
    struct fetch_ctx *f = arg; struct cursor c = {m, m->r.text + 2, 0}; char word[64];
    if (next(&c, word, sizeof(word), NULL, NULL) != T_ATOM || next(&c, word, sizeof(word), NULL, NULL) != T_ATOM || strcasecmp(word, "FETCH")) return 0;
    if (next(&c, NULL, 0, NULL, NULL) != T_OPEN) return -EPROTO;
    unsigned long uid = 0; unsigned server = 0; int have_flags = 0; const char *body = NULL; size_t body_len = 0; int have_body = 0;
    for (;;) {
        enum token t = next(&c, word, sizeof(word), NULL, NULL);
        if (t == T_CLOSE || t == T_END) break;
        if (t != T_ATOM) return -EPROTO;
        if (!strcasecmp(word, "UID")) { if (next(&c, word, sizeof(word), NULL, NULL) != T_ATOM) return -EPROTO; uid = strtoul(word, NULL, 10); }
        else if (!strcasecmp(word, "FLAGS")) {
            if (next(&c, NULL, 0, NULL, NULL) != T_OPEN) return -EPROTO;
            have_flags = 1;
            while ((t = next(&c, word, sizeof(word), NULL, NULL)) == T_ATOM) { if (!strcasecmp(word, "\\Seen")) server |= 1; if (!strcasecmp(word, "\\Answered")) server |= 2; }
            if (t != T_CLOSE) return -EPROTO;
        } else if (!strncasecmp(word, "BODY[", 5) || !strcasecmp(word, "RFC822")) {
            t = next(&c, NULL, 0, &body, &body_len); have_body = 1;
            if (t == T_STRING) body = NULL;                         /* a quoted body cannot hold a message (CRLF) */
        } else skip_value(&c, next(&c, NULL, 0, NULL, NULL));
    }
    if (!uid) return 0;
    struct state *st = f->st;
    if (!f->download) {
        for (unsigned i = 0; i < st->count; i++) if (st->e[i].uid == uid) {
            st->e[i].seen = 1;
            if (have_flags && server != st->e[i].server) {
                unsigned local = store_flags(f->s, f->folder, st->e[i].file);
                (void)store_set_flags(f->s, f->folder, st->e[i].file, (local & ~(unsigned)(MAIL_FLAG_READ | MAIL_FLAG_REPLIED)) | local_flags(server));
                st->e[i].server = server;
            }
        }
        return 0;
    }
    if (uid <= st->last || !have_body) return 0;                    /* n:* also returns the newest message when nothing is new */
    if (!body) { f->r->skipped++; st->last = uid; return 0; }       /* larger than a message may be */
    char file[24] = "";
    int e = store_add(f->s, f->folder, body, body_len, local_flags(server), file);
    if (!e) e = state_add(st, uid, file, server);
    if (e) return e;
    st->last = uid; f->r->received++; return 0;
}
static int message_exists(const struct mail_store *s, const char *folder, const char *file)
{ char dir[512], path[600]; struct stat st; if (store_folder_dir(s, folder, dir, sizeof(dir))) return 0; snprintf(path, sizeof(path), "%s/%s", dir, file); return !stat(path, &st); }
static int sync_mailbox(struct imap *m, const struct mail_store *s, const struct mail_account *a, const char *mailbox, struct mail_result *r)
{
    char encoded[128], folder[200], path[600], name[160]; int e = store_imap_encode(mailbox, encoded, sizeof(encoded)); if (e) return e;
    snprintf(folder, sizeof(folder), "IMAP/%s/%s", a->id, encoded);   /* l10n-ignore: on-disk names */
    if ((e = state_path(s, folder, path, sizeof(path)))) return e;
    quote(mailbox, name, sizeof(name));
    m->exists = 0; m->uidvalidity = 0;
    if ((e = run(m, NULL, NULL, NULL, "SELECT %s", name))) return e;   /* l10n-ignore: protocol or interchange text */
    struct state st; if ((e = state_load(path, &st))) return e;
    if (!m->uidvalidity || st.uidvalidity != m->uidvalidity) {      /* new or reset mailbox: the cached UIDs are void */
        for (unsigned i = 0; i < st.count; i++) (void)store_delete(s, folder, st.e[i].file);
        st.count = 0; st.last = 0; st.uidvalidity = m->uidvalidity;
    }
    /* Local changes first. */
    int expunge = 0;
    for (unsigned i = 0; !e && i < st.count; i++) {
        struct entry *x = &st.e[i]; char set[32]; snprintf(set, sizeof(set), "%lu", x->uid);
        if (!message_exists(s, folder, x->file)) {
            e = run(m, NULL, NULL, NULL, "UID STORE %s +FLAGS.SILENT (\\Deleted)", set);   /* l10n-ignore: protocol or interchange text */
            x->uid = 0; expunge = 1; continue;
        }
        unsigned want = imap_flags(store_flags(s, folder, x->file)), add = want & ~x->server, drop = x->server & ~want;
        static const char *const lists[4] = {"", "\\Seen", "\\Answered", "\\Seen \\Answered"};   /* l10n-ignore: protocol or interchange text */
        if (!e && add) e = run(m, NULL, NULL, NULL, "UID STORE %s +FLAGS.SILENT (%s)", set, lists[add]);   /* l10n-ignore: protocol or interchange text */
        if (!e && drop) e = run(m, NULL, NULL, NULL, "UID STORE %s -FLAGS.SILENT (%s)", set, lists[drop]);   /* l10n-ignore: protocol or interchange text */
        if (!e) x->server = want;
    }
    if (!e && expunge) e = run(m, NULL, NULL, NULL, "EXPUNGE");   /* l10n-ignore: protocol or interchange text */
    unsigned kept = 0; for (unsigned i = 0; i < st.count; i++) if (st.e[i].uid) st.e[kept++] = st.e[i];
    st.count = kept;
    /* Then the server's flags and expunges, then the new messages. */
    struct fetch_ctx f = {s, folder, &st, 0, r, 0};
    for (unsigned i = 0; i < st.count; i++) st.e[i].seen = 0;
    if (!e && st.count && m->exists) e = run(m, on_fetch, &f, NULL, "UID FETCH 1:%lu (UID FLAGS)", st.last);   /* l10n-ignore: protocol or interchange text */
    if (!e) {
        kept = 0;
        for (unsigned i = 0; i < st.count; i++) { if (st.e[i].seen && m->exists) st.e[kept++] = st.e[i]; else (void)store_delete(s, folder, st.e[i].file); }
        st.count = kept;
    }
    f.download = 1;
    if (!e && m->exists) e = run(m, on_fetch, &f, NULL, "UID FETCH %lu:* (UID FLAGS BODY.PEEK[])", st.last + 1);   /* l10n-ignore: protocol or interchange text */
    int saved = state_save(path, &st);                              /* whatever was stored is recorded, even after an error */
    free(st.e); return e ? e : saved;
}
/* ---- round 4: the Sent folder on the server and folder management ---- */
static int last_component_is(const char *name, const char *want)
{
    const char *leaf = name;
    for (const char *p = name; *p; p++) if (*p == '/' || *p == '.') leaf = p + 1;
    return !strcasecmp(leaf, want);
}
static int sent_mailbox(struct imap *m, char out[128])
{
    struct list_ctx l = {calloc(IMAP_MAILBOXES, 128), 0, -1};
    if (!l.names) return -ENOMEM;
    int e = run(m, on_list, &l, NULL, "LIST \"\" \"*\"");   /* l10n-ignore: protocol or interchange text */
    static const char *const names[] = {"Sent Items", "Sent", "Sent Messages", "Sent Mail"};   /* l10n-ignore: server folder names */
    int at = l.sent;
    for (unsigned k = 0; !e && at < 0 && k < sizeof(names) / sizeof(names[0]); k++)
        for (unsigned i = 0; at < 0 && i < l.count; i++) if (last_component_is(l.names[i], names[k])) at = (int)i;
    if (!e && at >= 0) strcpy(out, l.names[at]);
    else if (!e) {                                                   /* Outlook Express creates "Sent Items" on the server */
        strcpy(out, "Sent Items");   /* l10n-ignore: server folder name */
        e = run(m, NULL, NULL, NULL, "CREATE \"Sent Items\"");   /* l10n-ignore: protocol or interchange text */
    }
    free(l.names); return e;
}
/* APPEND mailbox (\Seen) {n}: the message with CRLF line ends (RFC 3501 6.3.11). */
static int append(struct imap *m, const char *mailbox, const char *data, size_t n)
{
    size_t length = 0;
    for (size_t i = 0; i < n; i++) { if (data[i] == '\r' && i + 1 < n && data[i + 1] == '\n') continue; length += data[i] == '\n' || data[i] == '\r' ? 2 : 1; if (!data[i]) return -EPROTO; }
    char *crlf = malloc(length ? length : 1); if (!crlf) return -ENOMEM;
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        if (data[i] == '\r' && i + 1 < n && data[i + 1] == '\n') continue;
        if (data[i] == '\n' || data[i] == '\r') { crlf[o++] = '\r'; crlf[o++] = '\n'; } else crlf[o++] = data[i];
    }
    char name[160]; quote(mailbox, name, sizeof(name));
    m->literal = crlf; m->literal_len = length;
    int e = run(m, NULL, NULL, NULL, "APPEND %s (\\Seen) {%zu}", name, length);   /* l10n-ignore: protocol or interchange text */
    if (m->literal) e = e ? e : -EPROTO;                             /* the server never asked for the message */
    m->literal = NULL; free(crlf); return e;
}
static int upload_sent(struct imap *m, const struct mail_store *s)
{
    const char *sent = mail_standard_folders[MAIL_SENT];
    struct mail_summary *list; unsigned count; int e = store_list(s, sent, &list, &count); if (e) return e == -ENOENT ? 0 : e;
    char mailbox[128] = "";
    for (unsigned i = count; !e && i-- > 0;) {                       /* oldest first */
        if (!(list[i].flags & MAIL_FLAG_UPLOAD)) continue;
        if (!mailbox[0] && (e = sent_mailbox(m, mailbox))) break;
        char *data; size_t n; if ((e = store_read(s, sent, list[i].file, &data, &n))) break;
        e = append(m, mailbox, data, n); free(data);
        if (!e) e = store_set_flags(s, sent, list[i].file, list[i].flags & ~(unsigned)MAIL_FLAG_UPLOAD);
    }
    free(list); return e;
}
/* UTF-8 to modified UTF-7 (RFC 3501 5.1.3). */
int imap_encode_name(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p;) {
        if (*p >= 0x20 && *p < 0x7f) {
            if (o + 3 >= cap) return -E2BIG;
            out[o++] = (char)*p; if (*p == '&') out[o++] = '-';
            p++; continue;
        }
        if (*p < 0x20 || *p == 0x7f) return -EINVAL;
        unsigned short units[64]; unsigned n = 0;                    /* a run of non-ASCII characters as UTF-16 */
        while (*p && (*p < 0x20 || *p >= 0x7f)) {
            if (*p < 0x80) return -EINVAL;
            unsigned cp, k = *p >= 0xf0 ? 3 : *p >= 0xe0 ? 2 : *p >= 0xc0 ? 1 : 0;
            if (!k) return -EINVAL;
            cp = *p & (0x3f >> k);
            for (unsigned j = 1; j <= k; j++) { if ((p[j] & 0xc0) != 0x80) return -EINVAL; cp = cp << 6 | (p[j] & 0x3f); }
            p += k + 1;
            if (n + 2 > 64) return -E2BIG;
            if (cp >= 0x10000) { cp -= 0x10000; units[n++] = (unsigned short)(0xd800 | cp >> 10); units[n++] = (unsigned short)(0xdc00 | (cp & 0x3ff)); }
            else units[n++] = (unsigned short)cp;
        }
        if (o + 2 + (n * 16 + 5) / 6 + 1 >= cap) return -E2BIG;
        out[o++] = '&';
        unsigned bits = 0, value = 0;
        for (unsigned i = 0; i < n; i++) {
            value = value << 16 | units[i]; bits += 16;
            while (bits >= 6) { bits -= 6; out[o++] = (char)(((value >> bits) & 63) == 63 ? ',' : B64[(value >> bits) & 63]); }
        }
        if (bits) out[o++] = (char)(((value << (6 - bits)) & 63) == 63 ? ',' : B64[(value << (6 - bits)) & 63]);
        out[o++] = '-';
    }
    if (o >= cap) return -E2BIG;
    out[o] = 0; return 0;
}
static int remove_tree(const char *dir)
{
    DIR *d = opendir(dir); if (!d) return errno == ENOENT ? 0 : -errno;
    struct dirent *x; int e = 0; char path[700];
    while (!e && (x = readdir(d))) {
        if (!strcmp(x->d_name, ".") || !strcmp(x->d_name, "..")) continue;
        if (snprintf(path, sizeof(path), "%s/%s", dir, x->d_name) >= (int)sizeof(path)) { e = -ENAMETOOLONG; break; }
        struct stat st; if (stat(path, &st)) { e = -errno; break; }   /* the CiukiOS libc has no lstat; the cache holds no links */
        e = S_ISDIR(st.st_mode) ? remove_tree(path) : unlink(path) ? -errno : 0;
    }
    closedir(d);
    if (!e && rmdir(dir)) e = -errno;
    return e;
}
int imap_folder(struct mail_net *net, const struct mail_store *s, const struct mail_account *a, const char *password,
                enum imap_folder_op op, const char *name, const char *new_name)
{
    char mailbox[128], target[128], quoted[160], quoted_new[160];
    if (!name || !*name || (op == IMAP_RENAME && (!new_name || !*new_name))) return -EINVAL;
    int e = imap_encode_name(name, mailbox, sizeof(mailbox)); if (e) return e;
    if (op == IMAP_RENAME && (e = imap_encode_name(new_name, target, sizeof(target)))) return e;
    if (op != IMAP_CREATE && !strcasecmp(mailbox, "INBOX")) return -EPERM;   /* l10n-ignore: RFC 3501 6.3.4: INBOX cannot be deleted */
    quote(mailbox, quoted, sizeof(quoted)); if (op == IMAP_RENAME) quote(target, quoted_new, sizeof(quoted_new));
    struct imap *m = calloc(1, sizeof(*m)); if (!m) return -ENOMEM;
    m->c.fd = -1;
    e = imap_open(m, net, a, password);
    if (!e) {
        if (op == IMAP_CREATE) e = run(m, NULL, NULL, NULL, "CREATE %s", quoted);   /* l10n-ignore: protocol or interchange text */
        else if (op == IMAP_RENAME) e = run(m, NULL, NULL, NULL, "RENAME %s %s", quoted, quoted_new);   /* l10n-ignore: protocol or interchange text */
        else e = run(m, NULL, NULL, NULL, "DELETE %s", quoted);   /* l10n-ignore: protocol or interchange text */
    }
    imap_close(m); free(m);
    if (e || op == IMAP_CREATE) return e;
    /* The local cache follows the server. */
    char encoded[128], folder[200], dir[512];
    if (store_imap_encode(mailbox, encoded, sizeof(encoded))) return 0;
    snprintf(folder, sizeof(folder), "IMAP/%s/%s", a->id, encoded);   /* l10n-ignore: on-disk names */
    if (store_folder_dir(s, folder, dir, sizeof(dir))) return 0;
    if (op == IMAP_DELETE) return remove_tree(dir) == -ENOENT ? 0 : 0;
    char renamed[200], to[512];
    if (store_imap_encode(target, encoded, sizeof(encoded))) return 0;
    snprintf(renamed, sizeof(renamed), "IMAP/%s/%s", a->id, encoded);   /* l10n-ignore: on-disk names */
    if (!store_folder_dir(s, renamed, to, sizeof(to)) && rename(dir, to) && errno != ENOENT) (void)remove_tree(dir);   /* a stale cache is fetched again */
    return 0;
}
/* ---- fx-mail round 2: IDLE (RFC 2177) ---- */
static int idle_change(const char *t)
{
    unsigned long v; char what[16];
    if (sscanf(t, "* %lu %15s", &v, what) != 2) return 0;
    return !strcasecmp(what, "EXISTS") || !strcasecmp(what, "EXPUNGE") || !strcasecmp(what, "FETCH") || (!strcasecmp(what, "RECENT") && v);
}
/* Opens the account and enters IDLE on INBOX (EXAMINE, read-only): 0 at the server's continuation. */
static int idle_begin(struct imap *m, struct mail_net *net, const struct mail_account *a, const char *password, char tag[16], int *changed)
{
    int e = imap_open(m, net, a, password);
    if (!e && !has_cap(m, "IDLE")) e = -EOPNOTSUPP;
    if (!e) e = run(m, NULL, NULL, NULL, "EXAMINE \"INBOX\"");   /* l10n-ignore: protocol or interchange text */
    if (e) return e;
    snprintf(tag, 16, "a%u", ++m->tag);
    e = mail_sendf(&m->c, "%s IDLE", tag);   /* l10n-ignore: protocol or interchange text */
    if (!e) e = read_response(m);
    while (!e && !strncmp(m->r.text, "* ", 2)) { *changed |= idle_change(m->r.text); e = read_response(m); }
    if (!e && m->r.text[0] != '+') { mail_remember_error(&m->c); e = -EOPNOTSUPP; }   /* tagged NO/BAD: no IDLE after all */
    return e;
}
/* RFC 2177: DONE ends the command, then its tagged reply (untagged changes may come first). */
static int idle_end(struct imap *m, const char *tag, int *changed)
{
    size_t tl = strlen(tag);
    int e = mail_sendf(&m->c, "DONE");   /* l10n-ignore: protocol or interchange text */
    while (!e) {
        if ((e = read_response(m))) break;
        const char *t = m->r.text;
        if (!strncmp(t, tag, tl) && t[tl] == ' ') { if (strncasecmp(t + tl + 1, "OK", 2)) { mail_remember_error(&m->c); e = -EPROTO; } break; }
        if (!strncmp(t, "* ", 2)) *changed |= idle_change(t);
        else { e = -EPROTO; break; }
    }
    return e;
}
/* One account's failure: its result and the server's line, net->error cleared for the next. */
static void idle_failed(struct mail_net *net, struct imap_idle_account *x, int e)
{
    if (!x->result) { x->result = e; snprintf(x->error, sizeof(x->error), "%s", net->error); }   /* a change already seen is kept */
    net->error[0] = 0;
}
int imap_idle_accounts(struct mail_net *net, struct imap_idle_account *list, unsigned count, unsigned max_ms, volatile int *stop)
{
    if (!count || count > IMAP_IDLE_ACCOUNTS) return -EINVAL;
    struct imap *m[IMAP_IDLE_ACCOUNTS] = {0}; struct conn *c[IMAP_IDLE_ACCOUNTS] = {0};
    char tags[IMAP_IDLE_ACCOUNTS][16]; int idling[IMAP_IDLE_ACCOUNTS] = {0}, changes = 0, ok = 0, first = 0;
    uint64_t end = mail_now_ms() + (max_ms < IMAP_IDLE_MAX_MS ? max_ms : IMAP_IDLE_MAX_MS);
    #define HALTED() (*stop || (net->cancel && *net->cancel))
    for (unsigned i = 0; i < count; i++) {
        list[i].result = 0; list[i].error[0] = 0;            /* opened even when stopped already: DONE and LOGOUT follow at once */
        if (!(m[i] = calloc(1, sizeof(*m[i])))) { list[i].result = -ENOMEM; continue; }
        m[i]->c.fd = -1; net->error[0] = 0;
        int changed = 0, e = idle_begin(m[i], net, list[i].account, list[i].password, tags[i], &changed);
        if (e) { idle_failed(net, &list[i], e); continue; }
        idling[i] = 1; c[i] = &m[i]->c;
        if (changed) list[i].result = 1;
    }
    for (unsigned i = 0; i < count; i++) changes += list[i].result > 0;
    for (;;) {
        unsigned live = 0; for (unsigned i = 0; i < count; i++) live += idling[i];
        if (!live || changes || HALTED() || mail_now_ms() >= end) break;
        uint32_t ready = 0; int got = mail_conn_wait_any(c, count, 200, &ready);
        if (got < 0) { for (unsigned i = 0; i < count; i++) if (idling[i]) { idle_failed(net, &list[i], got); idling[i] = 0; c[i] = NULL; } break; }
        for (unsigned i = 0; i < count; i++) {
            if (!(ready & (1u << i)) || !idling[i]) continue;
            int e = read_response(m[i]);
            if (!e && !strncasecmp(m[i]->r.text, "* BYE", 5)) { mail_remember_error(&m[i]->c); e = -ECONNRESET; }
            if (e) { idle_failed(net, &list[i], e); idling[i] = 0; c[i] = NULL; continue; }
            if (idle_change(m[i]->r.text) && list[i].result == 0) { list[i].result = 1; changes++; }
        }
    }
    for (unsigned i = 0; i < count; i++) {
        if (idling[i]) {
            int changed = 0, e = idle_end(m[i], tags[i], &changed);
            if (e) idle_failed(net, &list[i], e);
            else if (changed && list[i].result == 0) { list[i].result = 1; changes++; }
            if (!e) ok = 1;
        }
        if (m[i]) { resp_clear(&m[i]->r); imap_close(m[i]); free(m[i]); }
        if (list[i].result < 0 && !first) first = list[i].result;
    }
    #undef HALTED
    net->error[0] = 0;
    return changes ? changes : ok || !first ? 0 : first;
}
int imap_idle(struct mail_net *net, const struct mail_account *a, const char *password, unsigned max_ms, volatile int *stop)
{
    struct imap_idle_account one = {a, password, 0, ""};
    int e = imap_idle_accounts(net, &one, 1, max_ms, stop);
    if (one.result < 0) { snprintf(net->error, sizeof(net->error), "%s", one.error); return one.result; }
    return e < 0 ? e : one.result > 0;
}
int imap_sync(struct mail_net *net, const struct mail_store *s, const struct mail_account *a, const char *password, struct mail_result *r)
{
    struct imap *m = calloc(1, sizeof(*m)); if (!m) return -ENOMEM;
    m->c.fd = -1;
    struct list_ctx l = {calloc(IMAP_MAILBOXES, 128), 0, -1};
    int e = l.names ? imap_open(m, net, a, password) : -ENOMEM;
    r->idle = !e && has_cap(m, "IDLE");
    if (!e) e = upload_sent(m, s);
    if (!e) e = run(m, on_list, &l, NULL, "LIST \"\" \"*\"");   /* l10n-ignore: protocol or interchange text */
    if (!e) { int inbox = 0; for (unsigned i = 0; i < l.count; i++) inbox |= !strcmp(l.names[i], "INBOX"); if (!inbox && l.count < IMAP_MAILBOXES) strcpy(l.names[l.count++], "INBOX"); }   /* l10n-ignore */
    for (unsigned i = 0; !e && i < l.count; i++) { mail_progress(net, i, l.count); e = sync_mailbox(m, s, a, l.names[i], r); }
    if (!e) mail_progress(net, l.count, l.count);
    imap_close(m); free(l.names); free(m); return e;
}
/* Modified UTF-7 (RFC 3501 section 5.1.3) to UTF-8 for display. */
void imap_display_name(const char *in, char *out, size_t cap)
{
    size_t o = 0; if (!cap) return;
    for (const char *p = in; *p && o + 1 < cap;) {
        if (*p != '&') { out[o++] = *p++; continue; }
        if (p[1] == '-') { out[o++] = '&'; p += 2; continue; }
        unsigned bits = 0, value = 0, high = 0; p++;
        for (; *p && *p != '-'; p++) {
            const char *k = *p == ',' ? B64 + 63 : strchr(B64, *p); if (!k || !*k) break;
            value = (value << 6) | (unsigned)(k - B64); bits += 6;
            if (bits < 16) continue;
            bits -= 16; unsigned unit = (value >> bits) & 0xffff, cp = unit;
            if (unit >= 0xd800 && unit < 0xdc00) { high = unit; continue; }
            if (unit >= 0xdc00 && unit < 0xe000) { if (!high) continue; cp = 0x10000 + ((high - 0xd800) << 10) + (unit - 0xdc00); high = 0; }
            char u[4]; size_t n = cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
            if (n == 1) u[0] = (char)cp;
            else if (n == 2) { u[0] = (char)(0xc0 | cp >> 6); u[1] = (char)(0x80 | (cp & 63)); }
            else if (n == 3) { u[0] = (char)(0xe0 | cp >> 12); u[1] = (char)(0x80 | ((cp >> 6) & 63)); u[2] = (char)(0x80 | (cp & 63)); }
            else { u[0] = (char)(0xf0 | cp >> 18); u[1] = (char)(0x80 | ((cp >> 12) & 63)); u[2] = (char)(0x80 | ((cp >> 6) & 63)); u[3] = (char)(0x80 | (cp & 63)); }
            if (o + n >= cap) break;
            memcpy(out + o, u, n); o += n;
        }
        if (*p == '-') p++;
    }
    out[o] = 0;
}
