/* SPDX-License-Identifier: MIT
 * Internet message format (NW-9). Sources: RFC 5322 (header fields,
 * folding, date), RFC 2045/2046 (MIME, multipart boundaries, base64 and
 * quoted-printable), RFC 2047 (encoded words), RFC 2231 (parameter values),
 * RFC 2183 (Content-Disposition), WHATWG/Unicode windows-1252 mapping. */
#include "mime.h"
#include <errno.h>
#ifdef __CIUKIOS__
#include <ciuki/abi.h>   /* EPROTO and the other network errno values of the ABI */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int wsp(int c) { return c == ' ' || c == '\t'; }
static size_t line_end(const char *s, size_t at, size_t end) { while (at < end && s[at] != '\n') at++; return at; }

size_t mime_body_offset(const char *m, size_t len)
{
    for (size_t at = 0; at < len;) {
        size_t e = line_end(m, at, len);
        size_t n = e - at; if (n && m[e - 1] == '\r' && e > at) n--;
        if (!n) return e < len ? e + 1 : len;
        at = e + 1;
    }
    return len;
}
/* Copies the unfolded value of header `name` from the header block [0,end). */
static int header_in(const char *m, size_t end, const char *name, char *out, size_t cap)
{
    size_t nl = strlen(name);
    if (!cap) return -E2BIG;
    out[0] = 0;
    for (size_t at = 0; at < end;) {
        size_t e = line_end(m, at, end);
        if (e == at || (e == at + 1 && m[at] == '\r')) break;
        if (!wsp(m[at]) && e - at > nl && m[at + nl] == ':' && !strncasecmp(m + at, name, nl)) {
            size_t o = 0; int big = 0; size_t p = at + nl + 1;
            while (p < e && wsp(m[p])) p++;
            for (;;) {
                for (; p < e; p++) {
                    if (m[p] == '\r') continue;
                    if (o + 1 >= cap) { big = 1; break; }
                    out[o++] = m[p];
                }
                if (big || e >= end) break;
                size_t next = e + 1;
                if (next >= end || !wsp(m[next])) break;
                p = next; e = line_end(m, next, end);   /* unfolding keeps the leading white space */
            }
            out[o] = 0;
            return big ? -E2BIG : 0;
        }
        at = e + 1;
    }
    return -ENOENT;
}
int mime_header_raw(const char *m, size_t len, const char *name, char *out, size_t cap)
{ return header_in(m, mime_body_offset(m, len), name, out, cap); }
int mime_header(const char *m, size_t len, const char *name, char *out, size_t cap)
{
    char *raw = malloc(cap * 2 + 64);
    if (!raw) return -ENOMEM;
    int e = header_in(m, mime_body_offset(m, len), name, raw, cap * 2 + 64);
    if (e != -ENOENT) { int d = mime_decode_words(raw, out, cap); if (!e) e = d; }
    else if (cap) out[0] = 0;
    free(raw); return e;
}

/* ---- codecs ---- */
static int b64(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' ? 62 : c == '/' ? 63 : -1;
}
size_t mime_base64_decode(const char *in, size_t n, unsigned char *out)
{
    unsigned acc = 0, bits = 0; size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        if (in[i] == '=') break;
        int v = b64((unsigned char)in[i]); if (v < 0) continue;
        acc = acc << 6 | (unsigned)v; bits += 6;
        if (bits >= 8) { bits -= 8; out[o++] = (unsigned char)(acc >> bits); acc &= (1u << bits) - 1; }
    }
    return o;
}
static int hex(int c) { return c >= '0' && c <= '9' ? c - '0' : lower(c) >= 'a' && lower(c) <= 'f' ? lower(c) - 'a' + 10 : -1; }
size_t mime_qp_decode(const char *in, size_t n, char *out, int header)
{
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        char c = in[i];
        if (c == '_' && header) { out[o++] = ' '; continue; }
        if (c != '=') {
            if (!header && (c == ' ' || c == '\t')) {        /* trailing white space before a line break is padding */
                size_t j = i; while (j < n && (in[j] == ' ' || in[j] == '\t')) j++;
                if (j == n || in[j] == '\r' || in[j] == '\n') { i = j - 1; continue; }
            }
            out[o++] = c; continue;
        }
        if (i + 1 < n && (in[i + 1] == '\r' || in[i + 1] == '\n')) { i += in[i + 1] == '\r' && i + 2 < n && in[i + 2] == '\n' ? 2 : 1; continue; }
        if (i + 2 < n && hex(in[i + 1]) >= 0 && hex(in[i + 2]) >= 0) { out[o++] = (char)(hex(in[i + 1]) * 16 + hex(in[i + 2])); i += 2; continue; }
        out[o++] = c;                                          /* a malformed escape is kept literally (RFC 2045 6.7 note) */
    }
    return o;
}
static const uint16_t cp1252[32] = {
    0x20ac, 0xfffd, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0xfffd, 0x017d, 0xfffd,
    0xfffd, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0xfffd, 0x017e, 0x0178 };
static size_t put_utf8(char *out, unsigned cp)
{
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xc0 | cp >> 6); out[1] = (char)(0x80 | (cp & 63)); return 2; }
    out[0] = (char)(0xe0 | cp >> 12); out[1] = (char)(0x80 | ((cp >> 6) & 63)); out[2] = (char)(0x80 | (cp & 63)); return 3;
}
static int valid_utf8(const unsigned char *s, size_t n)
{
    for (size_t i = 0; i < n;) {
        unsigned c = s[i], k = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : (c & 0xf8) == 0xf0 ? 3 : 9;
        if (k == 9 || (k == 1 && c < 0xc2) || i + k >= n + (k ? 0 : 1)) return 0;
        for (unsigned j = 1; j <= k; j++) if ((s[i + j] & 0xc0) != 0x80) return 0;
        i += k + 1;
    }
    return 1;
}
int mime_charset_utf8(const char *charset, const char *in, size_t n, char *out, size_t cap)
{
    const unsigned char *s = (const void *)in; size_t o = 0;
    int utf8 = !charset || !*charset || !strcasecmp(charset, "utf-8") || !strcasecmp(charset, "us-ascii") || !strcasecmp(charset, "ascii");
    if (utf8 && !valid_utf8(s, n)) utf8 = 0;                  /* mislabelled 8-bit text: show it as windows-1252 */
    int latin9 = charset && (!strcasecmp(charset, "iso-8859-15") || !strcasecmp(charset, "latin-9"));
    for (size_t i = 0; i < n; i++) {
        unsigned cp = s[i];
        if (utf8 || cp < 0x80) { if (o + 1 >= cap) return -E2BIG; out[o++] = (char)cp; continue; }
        if (cp < 0xa0 && charset && !strncasecmp(charset, "iso-8859-", 9)) cp = 0xfffd;
        else if (cp < 0xa0) cp = cp1252[cp - 0x80];
        if (latin9) { static const unsigned char from[8] = {0xa4, 0xa6, 0xa8, 0xb4, 0xb8, 0xbc, 0xbd, 0xbe};
            static const uint16_t to[8] = {0x20ac, 0x160, 0x161, 0x17d, 0x17e, 0x152, 0x153, 0x178};
            for (int j = 0; j < 8; j++) if (s[i] == from[j]) cp = to[j]; }
        if (o + 4 >= cap) return -E2BIG;
        o += put_utf8(out + o, cp);
    }
    out[o] = 0; return 0;
}
int mime_decode_words(const char *in, char *out, size_t cap)
{
    size_t o = 0, n = strlen(in); int big = 0, last_word = 0; size_t pending_space = 0, space_at = 0;
    char *scratch = malloc(n + 1), *text = malloc(n * 3 + 8);
    if (!scratch || !text) { free(scratch); free(text); return -ENOMEM; }
    for (size_t i = 0; i < n && !big;) {
        if (in[i] == '=' && in[i + 1] == '?') {
            const char *cs = in + i + 2, *q1 = strchr(cs, '?');
            const char *q2 = q1 && q1[1] && q1[2] == '?' ? q1 + 2 : NULL, *end = q2 ? strstr(q2 + 1, "?=") : NULL;
            if (q1 && q2 && end && (size_t)(q1 - cs) < 32 && !memchr(cs, ' ', (size_t)(end - cs))) {
                char charset[32]; memcpy(charset, cs, (size_t)(q1 - cs)); charset[q1 - cs] = 0;
                char *star = strchr(charset, '*'); if (star) *star = 0;    /* RFC 2231 language suffix */
                size_t raw = (size_t)(end - (q2 + 1)), got;
                if (lower(q1[1]) == 'b') got = mime_base64_decode(q2 + 1, raw, (unsigned char *)scratch);
                else got = mime_qp_decode(q2 + 1, raw, scratch, 1);
                if (mime_charset_utf8(charset, scratch, got, text, n * 3 + 8)) { big = 1; break; }
                if (last_word) o = space_at;                       /* white space between encoded words is dropped */
                size_t t = strlen(text);
                if (o + t >= cap) { big = 1; break; }
                memcpy(out + o, text, t); o += t; i = (size_t)(end - in) + 2; last_word = 1; pending_space = 0; continue;
            }
        }
        if (wsp(in[i])) { if (!pending_space) space_at = o; pending_space = 1; }
        else { last_word = 0; pending_space = 0; }
        if (o + 1 >= cap) { big = 1; break; }
        out[o++] = in[i++];
    }
    if (cap) out[o < cap ? o : cap - 1] = 0;
    free(scratch); free(text);
    return big ? -E2BIG : 0;
}

/* Content-Type/Disposition parameter (quoted, plain or RFC 2231 name*=charset'lang'%XX). */
static int param(const char *value, const char *key, char *out, size_t cap)
{
    size_t kl = strlen(key); out[0] = 0;
    for (const char *p = strchr(value, ';'); p; p = strchr(p + 1, ';')) {
        const char *k = p + 1; while (wsp(*k)) k++;
        int extended = 0;
        if (strncasecmp(k, key, kl)) continue;
        const char *v = k + kl;
        if (*v == '*') { extended = 1; v++; }
        while (wsp(*v)) v++;
        if (*v != '=') continue;
        v++; while (wsp(*v)) v++;
        char raw[512]; size_t o = 0;
        if (*v == '"') { for (v++; *v && *v != '"' && o + 1 < sizeof(raw); v++) { if (*v == '\\' && v[1]) v++; raw[o++] = *v; } }   /* l10n-ignore: protocol or interchange text */
        else for (; *v && *v != ';' && !wsp(*v) && o + 1 < sizeof(raw); v++) raw[o++] = *v;
        raw[o] = 0;
        if (extended) {
            char *a = strchr(raw, '\''), *b = a ? strchr(a + 1, '\'') : NULL;
            if (a && b) {
                char charset[32]; size_t cl = (size_t)(a - raw) < sizeof(charset) ? (size_t)(a - raw) : sizeof(charset) - 1;
                memcpy(charset, raw, cl); charset[cl] = 0;
                char bytes[512]; size_t bn = 0;
                for (char *s = b + 1; *s && bn + 1 < sizeof(bytes); s++)
                    if (*s == '%' && hex(s[1]) >= 0 && hex(s[2]) >= 0) { bytes[bn++] = (char)(hex(s[1]) * 16 + hex(s[2])); s += 2; }
                    else bytes[bn++] = *s;
                return mime_charset_utf8(charset, bytes, bn, out, cap);
            }
        }
        return mime_decode_words(raw, out, cap);
    }
    return -ENOENT;
}
static void main_value(const char *value, char *out, size_t cap)
{
    size_t o = 0; while (wsp(*value)) value++;
    for (; *value && *value != ';' && !wsp(*value) && o + 1 < cap; value++) out[o++] = (char)lower((unsigned char)*value);
    out[o] = 0;
}
/* Leaf parts of the entity in [start,end). */
static int walk(const char *m, size_t start, size_t end, unsigned depth, struct mime_part *parts, unsigned cap, unsigned *count, int digest)
{
    char ctype[512], disp[512], cte[64];
    size_t body = start + mime_body_offset(m + start, end - start);
    if (header_in(m + start, body - start, "Content-Type", ctype, sizeof(ctype)) < 0) strcpy(ctype, digest ? "message/rfc822" : "text/plain");
    if (header_in(m + start, body - start, "Content-Disposition", disp, sizeof(disp)) < 0) disp[0] = 0;
    if (header_in(m + start, body - start, "Content-Transfer-Encoding", cte, sizeof(cte)) < 0) cte[0] = 0;
    char type[64]; main_value(ctype, type, sizeof(type));
    if (!strchr(type, '/')) strcpy(type, "text/plain");
    if (!strncmp(type, "multipart/", 10) && depth < MIME_DEPTH) {
        char boundary[200];
        if (param(ctype, "boundary", boundary, sizeof(boundary)) || !*boundary) goto leaf;
        size_t bl = strlen(boundary), part = 0; int open = 0;
        for (size_t at = body; at < end;) {
            size_t e = line_end(m, at, end);
            if (e - at >= bl + 2 && m[at] == '-' && m[at + 1] == '-' && !memcmp(m + at + 2, boundary, bl)) {
                size_t tail = at + 2 + bl; int close = tail + 1 < e && m[tail] == '-' && m[tail + 1] == '-';
                if (open) {
                    size_t stop = at; if (stop > part && m[stop - 1] == '\n') stop--; if (stop > part && m[stop - 1] == '\r') stop--;
                    if (stop < part) stop = part;
                    int r = walk(m, part, stop, depth + 1, parts, cap, count, !strcmp(type, "multipart/digest"));
                    if (r < 0) return r;
                }
                if (close) return 0;
                open = 1; part = e < end ? e + 1 : end;
            }
            at = e + 1;
        }
        if (open && part < end) return walk(m, part, end, depth + 1, parts, cap, count, 0);   /* missing close delimiter */
        return 0;
    }
leaf:
    if (*count >= cap) return -E2BIG;
    struct mime_part *p = &parts[(*count)++];
    memset(p, 0, sizeof(*p));
    snprintf(p->type, sizeof(p->type), "%s", type);
    if (param(ctype, "charset", p->charset, sizeof(p->charset)) < 0) p->charset[0] = 0;
    main_value(cte, p->encoding, sizeof(p->encoding));
    if (param(disp, "filename", p->name, sizeof(p->name)) < 0 && param(ctype, "name", p->name, sizeof(p->name)) < 0) p->name[0] = 0;
    char dtype[32]; main_value(disp, dtype, sizeof(dtype));
    p->attachment = !strcmp(dtype, "attachment") || (p->name[0] && strncmp(type, "text/", 5)) || (!strcmp(type, "message/rfc822"));
    if (!strcmp(type, "message/rfc822") && !p->name[0]) strcpy(p->name, "message.eml");
    p->body = body; p->length = end > body ? end - body : 0;
    return 0;
}
int mime_parts(const char *m, size_t len, struct mime_part *parts, unsigned cap)
{ unsigned count = 0; int r = walk(m, 0, len, 0, parts, cap, &count, 0); return r < 0 && r != -E2BIG ? r : (int)count; }
int mime_decode(const char *m, const struct mime_part *p, char **out, size_t *length)
{
    const char *raw = m + p->body; size_t n = p->length;
    char *bytes = malloc(n + 4); if (!bytes) return -ENOMEM;
    size_t got;
    if (!strcmp(p->encoding, "base64")) got = mime_base64_decode(raw, n, (unsigned char *)bytes);
    else if (!strcmp(p->encoding, "quoted-printable")) got = mime_qp_decode(raw, n, bytes, 0);
    else { memcpy(bytes, raw, n); got = n; }
    bytes[got] = 0;
    if (strncmp(p->type, "text/", 5) || p->attachment) { *out = bytes; if (length) *length = got; return 0; }   /* attachments keep their bytes */
    size_t cap = got * 3 + 8; char *text = malloc(cap);
    if (!text) { free(bytes); return -ENOMEM; }
    int e = mime_charset_utf8(p->charset, bytes, got, text, cap); free(bytes);
    if (e) { free(text); return e; }
    /* Line ends as the editor wants them: LF only. */
    size_t o = 0; for (size_t i = 0; text[i]; i++) if (text[i] != '\r' || text[i + 1] != '\n') text[o++] = text[i];
    text[o] = 0; *out = text; if (length) *length = o; return 0;
}
static void strip_html(char *s)
{
    size_t o = 0; int skip = 0;
    for (size_t i = 0; s[i];) {
        if (s[i] == '<') {
            char tag[16]; size_t t = 0, j = i + 1; int closing = s[j] == '/'; if (closing) j++;
            while (s[j] && t + 1 < sizeof(tag) && ((s[j] | 32) >= 'a' && (s[j] | 32) <= 'z')) tag[t++] = (char)lower((unsigned char)s[j++]);
            tag[t] = 0;
            if (!strcmp(tag, "style") || !strcmp(tag, "script")) skip = !closing;
            if (!skip && (!strcmp(tag, "br") || (closing && (!strcmp(tag, "p") || !strcmp(tag, "div") || !strcmp(tag, "tr"))))) s[o++] = '\n';
            char *gt = strchr(s + i, '>'); if (!gt) break; i = (size_t)(gt - s) + 1; continue;
        }
        if (skip) { i++; continue; }
        if (s[i] == '&') {
            static const struct { const char *name; unsigned cp; } ent[] = {{"amp;", '&'}, {"lt;", '<'}, {"gt;", '>'}, {"quot;", '"'}, {"nbsp;", 0xa0}, {"apos;", '\''}};   /* l10n-ignore: protocol or interchange text */
            unsigned cp = 0; size_t used = 0;
            for (unsigned k = 0; k < sizeof(ent) / sizeof(ent[0]); k++) if (!strncmp(s + i + 1, ent[k].name, strlen(ent[k].name))) { cp = ent[k].cp; used = strlen(ent[k].name) + 1; }
            if (!cp && s[i + 1] == '#') { char *end; unsigned long v = strtoul(s + i + 2, &end, 10); if (*end == ';' && v && v < 0x10000) { cp = (unsigned)v; used = (size_t)(end - (s + i)) + 1; } }
            if (cp && put_utf8((char[4]){0}, cp) <= used) { o += put_utf8(s + o, cp); i += used; continue; }
        }
        if (s[i] == '\n' || s[i] == '\r') { if (o && s[o - 1] != ' ' && s[o - 1] != '\n') s[o++] = ' '; i++; continue; }
        s[o++] = s[i++];
    }
    s[o] = 0;
}
int mime_display_text(const char *m, size_t len, char **out)
{
    struct mime_part *parts = calloc(MIME_PARTS, sizeof(*parts)); if (!parts) return -ENOMEM;
    int n = mime_parts(m, len, parts, MIME_PARTS), html = -1, plain = -1;
    for (int i = 0; i < n; i++) {
        if (parts[i].attachment) continue;
        if (plain < 0 && !strcmp(parts[i].type, "text/plain")) plain = i;
        if (html < 0 && !strcmp(parts[i].type, "text/html")) html = i;
    }
    int e = 0;
    if (plain >= 0 || html >= 0) { e = mime_decode(m, &parts[plain >= 0 ? plain : html], out, NULL); if (!e && plain < 0) strip_html(*out); }
    else { *out = calloc(1, 1); if (!*out) e = -ENOMEM; }
    free(parts); return n < 0 ? (e ? e : n) : e;
}
int mime_addresses(const char *list, char addresses[][160], unsigned cap)
{
    unsigned n = 0; const char *p = list;
    while (*p && n < cap) {
        const char *start = p; int quote = 0, angle = 0;
        for (; *p && (quote || angle || *p != ','); p++) { if (*p == '"') quote = !quote; else if (!quote && *p == '<') angle = 1; else if (!quote && *p == '>') angle = 0; }
        const char *lt = NULL, *gt = NULL;
        for (const char *s = start; s < p; s++) { if (*s == '<') lt = s; if (*s == '>' && lt) gt = s; }
        const char *a = lt && gt ? lt + 1 : start, *b = lt && gt ? gt : p;
        while (a < b && wsp(*a)) a++; while (b > a && (wsp(b[-1]) || b[-1] == '\r' || b[-1] == '\n')) b--;
        if (b > a && (size_t)(b - a) < 160 && memchr(a, '@', (size_t)(b - a))) { memcpy(addresses[n], a, (size_t)(b - a)); addresses[n][b - a] = 0; n++; }
        if (*p == ',') p++;
    }
    return (int)n;
}
void mime_display_name(const char *mailbox, char *out, size_t cap)
{
    const char *lt = strchr(mailbox, '<'); size_t o = 0;
    if (lt && lt != mailbox) {
        const char *a = mailbox, *b = lt;
        while (a < b && (wsp(*a) || *a == '"')) a++; while (b > a && (wsp(b[-1]) || b[-1] == '"')) b--;   /* l10n-ignore: protocol or interchange text */
        if (b > a) { for (; a < b && o + 1 < cap; a++) out[o++] = *a; out[o] = 0; return; }
    }
    char one[1][160];
    if (mime_addresses(mailbox, one, 1) == 1) snprintf(out, cap, "%s", one[0]); else snprintf(out, cap, "%s", mailbox);
}

/* ---- composition ---- */
struct buf { char *data; size_t used, cap; int error; };
static void put(struct buf *b, const char *s, size_t n)
{
    if (b->error) return;
    if (b->used + n + 1 > MIME_MESSAGE_MAX) { b->error = -EFBIG; return; }
    if (b->used + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 4096; while (cap < b->used + n + 1) cap *= 2;
        char *d = realloc(b->data, cap); if (!d) { b->error = -ENOMEM; return; }
        b->data = d; b->cap = cap;
    }
    memcpy(b->data + b->used, s, n); b->used += n; b->data[b->used] = 0;
}
static void puts_(struct buf *b, const char *s) { put(b, s, strlen(s)); }
static int ascii(const char *s) { for (; *s; s++) if ((unsigned char)*s >= 0x80) return 0; return 1; }
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static void base64(struct buf *b, const unsigned char *s, size_t n, int lines)
{
    char quad[4]; unsigned column = 0;
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = (unsigned)s[i] << 16 | (i + 1 < n ? (unsigned)s[i + 1] << 8 : 0) | (i + 2 < n ? s[i + 2] : 0);
        quad[0] = B64[v >> 18]; quad[1] = B64[(v >> 12) & 63]; quad[2] = i + 1 < n ? B64[(v >> 6) & 63] : '='; quad[3] = i + 2 < n ? B64[v & 63] : '=';
        put(b, quad, 4); column += 4;
        if (lines && column >= 76 && i + 3 < n) { put(b, "\r\n", 2); column = 0; }
    }
    if (lines) put(b, "\r\n", 2);
}
/* RFC 2047 B words of at most 75 characters, never splitting a UTF-8 sequence. */
static void encoded_words(struct buf *b, const char *s)
{
    size_t n = strlen(s), at = 0; int first = 1;
    while (at < n) {
        size_t take = n - at < 45 ? n - at : 45;
        while (at + take < n && ((unsigned char)s[at + take] & 0xc0) == 0x80) take--;
        if (!first) puts_(b, "\r\n ");
        puts_(b, "=?UTF-8?B?"); base64(b, (const unsigned char *)s + at, take, 0); puts_(b, "?=");
        at += take; first = 0;
    }
}
static void address_header(struct buf *b, const char *name, const char *value)
{
    if (!value || !*value) return;
    puts_(b, name); puts_(b, ": ");
    if (ascii(value)) puts_(b, value);
    else for (const char *p = value; *p;) {
        const char *start = p; int quote = 0;
        for (; *p && (quote || *p != ','); p++) if (*p == '"') quote = !quote;
        const char *lt = memchr(start, '<', (size_t)(p - start));
        char phrase[200]; size_t pl = 0;
        const char *a = start; while (a < (lt ? lt : p) && (wsp(*a) || *a == '"')) a++;
        const char *z = lt ? lt : p; while (z > a && (wsp(z[-1]) || z[-1] == '"')) z--;
        if (lt && z > a && (size_t)(z - a) < sizeof(phrase)) { memcpy(phrase, a, (size_t)(z - a)); pl = (size_t)(z - a); }
        phrase[pl] = 0;
        if (start != value) puts_(b, ", ");
        if (pl && !ascii(phrase)) { encoded_words(b, phrase); puts_(b, " "); put(b, lt, (size_t)(p - lt)); }
        else { while (start < p && wsp(*start)) start++; put(b, start, (size_t)(p - start)); }
        if (*p == ',') p++;
    }
    puts_(b, "\r\n");
}
static void text_header(struct buf *b, const char *name, const char *value)
{
    if (!value || !*value) return;
    puts_(b, name); puts_(b, ": ");
    if (ascii(value)) puts_(b, value); else encoded_words(b, value);
    puts_(b, "\r\n");
}
static int safe_header(const char *s) { return !s || !strpbrk(s, "\r\n"); }
/* Body as CRLF lines; quoted-printable UTF-8 when not plain short ASCII lines. */
static void body_part_type(struct buf *b, const char *text, const char *type)
{
    int qp = !ascii(text); size_t column = 0;
    for (const char *p = text; *p && !qp; p++) { if (*p == '\n') column = 0; else if (++column > 998) qp = 1; }
    puts_(b, "Content-Type: "); puts_(b, type); puts_(b, ";\r\n\tcharset=\"");   /* l10n-ignore: protocol or interchange text */
    puts_(b, qp ? "utf-8" : "us-ascii");
    puts_(b, "\"\r\nContent-Transfer-Encoding: ");
    puts_(b, qp ? "quoted-printable" : "7bit");
    puts_(b, "\r\n\r\n");
    column = 0; int line_start = 1;
    for (const char *p = text; *p; p++) {
        if (*p == '\r' && p[1] == '\n') continue;
        if (*p == '\n' || *p == '\r') { put(b, "\r\n", 2); column = 0; line_start = 1; continue; }
        unsigned char c = (unsigned char)*p; line_start = 0;
        if (!qp) { put(b, p, 1); continue; }
        char esc[4]; size_t n = 1;
        int end_of_line = !p[1] || p[1] == '\n' || p[1] == '\r';
        if (c == '=' || c >= 0x80 || (c < 32 && c != '\t') || ((c == ' ' || c == '\t') && end_of_line) || (c == '.' && !column)) { snprintf(esc, sizeof(esc), "=%02X", c); n = 3; }
        else esc[0] = (char)c;
        if (column + n > 75) { put(b, "=\r\n", 3); column = 0; }
        put(b, esc, n); column += n;
    }
    if (!line_start) put(b, "\r\n", 2);
}
static void body_part(struct buf *b, const char *text) { body_part_type(b, text, "text/plain"); }   /* l10n-ignore: protocol or interchange text */
/* The HTML copy of a plain body, in the form Outlook Express 5 sends: one
 * DIV per line, an empty line as &nbsp;, markup characters escaped. */
static char *html_of(const char *text)
{
    struct buf h = {0};
    puts_(&h, "<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.0 Transitional//EN\">\n<HTML><HEAD>\n"   /* l10n-ignore: protocol or interchange text */
              "<META http-equiv=Content-Type content=\"text/html; charset=utf-8\">\n</HEAD>\n<BODY>\n");   /* l10n-ignore: protocol or interchange text */
    for (const char *p = text; *p;) {
        const char *e = strchr(p, '\n'); size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n && p[n - 1] == '\r') n--;
        puts_(&h, "<DIV>");
        if (!n) puts_(&h, "&nbsp;");
        for (size_t i = 0; i < n; i++) {
            char c = p[i];
            if (c == '&') puts_(&h, "&amp;"); else if (c == '<') puts_(&h, "&lt;"); else if (c == '>') puts_(&h, "&gt;"); else if (c == '"') puts_(&h, "&quot;");   /* l10n-ignore: HTML entities */
            else if (c == ' ' && (i == 0 || p[i - 1] == ' ')) puts_(&h, "&nbsp;");   /* runs of spaces survive the HTML rendering */
            else put(&h, &c, 1);
        }
        puts_(&h, "</DIV>\n");
        if (!e) break;
        p = e + 1;
    }
    puts_(&h, "</BODY></HTML>\n");
    if (h.error) { free(h.data); return NULL; }
    return h.data;
}
/* text/plain and text/html alternatives (RFC 2046 5.1.4), plain first. */
static int alternative_part(struct buf *b, const char *text, const struct mime_compose *c, int nested)
{
    char boundary[64], *html = html_of(text); if (!html) return -ENOMEM;
    snprintf(boundary, sizeof(boundary), "----=_NextPart_%03d_%04X_%08lX.%08X", nested, c->serial & 0xffffu, (unsigned long)c->date, 0x01c0ffeeu ^ c->serial);
    puts_(b, "Content-Type: multipart/alternative;\r\n\tboundary=\""); puts_(b, boundary); puts_(b, "\"\r\n\r\n");   /* l10n-ignore: protocol or interchange text */
    if (!nested) puts_(b, "This is a multi-part message in MIME format.\r\n\r\n");   /* l10n-ignore: protocol or interchange text */
    puts_(b, "--"); puts_(b, boundary); puts_(b, "\r\n"); body_part(b, text);
    puts_(b, "\r\n--"); puts_(b, boundary); puts_(b, "\r\n"); body_part_type(b, html, "text/html");   /* l10n-ignore: protocol or interchange text */
    puts_(b, "\r\n--"); puts_(b, boundary); puts_(b, "--\r\n");
    free(html); return 0;
}
static const char *content_type_for(const char *name)
{
    static const struct { const char *ext, *type; } table[] = {
        {"txt", "text/plain"}, {"htm", "text/html"}, {"html", "text/html"}, {"jpg", "image/jpeg"}, {"jpeg", "image/jpeg"},
        {"gif", "image/gif"}, {"png", "image/png"}, {"bmp", "image/bmp"}, {"zip", "application/x-zip-compressed"},
        {"pdf", "application/pdf"}, {"wav", "audio/wav"}, {"mid", "audio/mid"}, {"doc", "application/msword"},
        {"rtf", "application/rtf"}, {"eml", "message/rfc822"}, {"vcf", "text/x-vcard"}};
    const char *dot = strrchr(name, '.');
    if (dot) for (unsigned i = 0; i < sizeof(table) / sizeof(table[0]); i++) if (!strcasecmp(dot + 1, table[i].ext)) return table[i].type;
    return "application/octet-stream";
}
static int attachment(struct buf *b, const char *boundary, const struct mime_attachment *a)
{
    int fd = open(a->path, O_RDONLY); if (fd < 0) return -errno;
    struct stat st; int e = fstat(fd, &st) ? -errno : !S_ISREG(st.st_mode) ? -EINVAL : st.st_size > (off_t)(MIME_MESSAGE_MAX / 4 * 3) ? -EFBIG : 0;
    unsigned char *data = e ? NULL : malloc((size_t)st.st_size + 1);
    if (!e && !data) e = -ENOMEM;
    size_t got = 0;
    while (!e && got < (size_t)st.st_size) { ssize_t r = read(fd, data + got, (size_t)st.st_size - got); if (r < 0 && errno == EINTR) continue; if (r <= 0) e = r ? -errno : -EIO; else got += (size_t)r; }
    close(fd);
    if (!e) {
        const char *name = a->name && *a->name ? a->name : strrchr(a->path, '/') ? strrchr(a->path, '/') + 1 : a->path;
        if (strpbrk(name, "\"\\\r\n")) e = -EINVAL;
        else {
            puts_(b, "\r\n--"); puts_(b, boundary); puts_(b, "\r\nContent-Type: "); puts_(b, content_type_for(name));
            puts_(b, ";\r\n\tname=\""); if (ascii(name)) puts_(b, name); else encoded_words(b, name);
            puts_(b, "\"\r\nContent-Transfer-Encoding: base64\r\nContent-Disposition: attachment;\r\n\tfilename=\"");   /* l10n-ignore: protocol or interchange text */
            if (ascii(name)) puts_(b, name); else encoded_words(b, name);
            puts_(b, "\"\r\n\r\n"); base64(b, data, got, 1);
        }
    }
    free(data); return e;
}
int mime_build(const struct mime_compose *c, char **out, size_t *length)
{
    if (!safe_header(c->from) || !safe_header(c->to) || !safe_header(c->cc) || !safe_header(c->bcc) || !safe_header(c->subject) ||
        !safe_header(c->newsgroups) || !safe_header(c->in_reply_to) || !safe_header(c->references) || !c->from || !*c->from) return -EINVAL;
    struct buf b = {0}; char line[256], boundary[64];
    address_header(&b, "From", c->from);
    address_header(&b, "To", c->to); address_header(&b, "Cc", c->cc);
    if (c->keep_bcc) address_header(&b, "Bcc", c->bcc);
    if (c->newsgroups && *c->newsgroups) { puts_(&b, "Newsgroups: "); puts_(&b, c->newsgroups); puts_(&b, "\r\n"); }
    text_header(&b, "Subject", c->subject ? c->subject : "");
    static const char days[] = "SunMonTueWedThuFriSat", months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    struct tm tm; time_t when = c->date; gmtime_r(&when, &tm);
    snprintf(line, sizeof(line), "Date: %.3s, %d %.3s %d %02d:%02d:%02d +0000\r\n", days + tm.tm_wday * 3, tm.tm_mday, months + tm.tm_mon * 3, tm.tm_year + 1900, tm.tm_hour, tm.tm_min, tm.tm_sec);   /* l10n-ignore: protocol or interchange text */
    puts_(&b, line);
    snprintf(line, sizeof(line), "Message-ID: <%08lx.%04x.ciukios@%s>\r\n", (unsigned long)when, c->serial & 0xffffu, c->host && *c->host && !strpbrk(c->host, "<>\r\n ") ? c->host : "localhost");   /* l10n-ignore: protocol or interchange text */
    puts_(&b, line);
    if (c->in_reply_to && *c->in_reply_to) { puts_(&b, "In-Reply-To: "); puts_(&b, c->in_reply_to); puts_(&b, "\r\n"); }
    if (c->references && *c->references) { puts_(&b, "References: "); puts_(&b, c->references); puts_(&b, "\r\n"); }
    puts_(&b, "MIME-Version: 1.0\r\nX-Mailer: CiukiOS Mail and News\r\n");   /* l10n-ignore: protocol or interchange text */
    int e = 0;
    if (c->attachment_count) {
        snprintf(boundary, sizeof(boundary), "----=_NextPart_000_%04X_%08lX.%08X", c->serial & 0xffffu, (unsigned long)when, 0x01c0ffeeu ^ c->serial);
        puts_(&b, "Content-Type: multipart/mixed;\r\n\tboundary=\""); puts_(&b, boundary);   /* l10n-ignore: protocol or interchange text */
        puts_(&b, "\"\r\n\r\nThis is a multi-part message in MIME format.\r\n\r\n--"); puts_(&b, boundary); puts_(&b, "\r\n");   /* l10n-ignore: protocol or interchange text */
        if (c->html) e = alternative_part(&b, c->body ? c->body : "", c, 1); else body_part(&b, c->body ? c->body : "");
        for (unsigned i = 0; !e && i < c->attachment_count; i++) e = attachment(&b, boundary, &c->attachments[i]);
        puts_(&b, "\r\n--"); puts_(&b, boundary); puts_(&b, "--\r\n");
    } else if (c->html) e = alternative_part(&b, c->body ? c->body : "", c, 0);
    else body_part(&b, c->body ? c->body : "");
    if (!e) e = b.error;
    if (e) { free(b.data); return e; }
    *out = b.data; *length = b.used; return 0;
}
size_t mime_strip_bcc(char *m, size_t len)
{
    size_t end = mime_body_offset(m, len);
    for (size_t at = 0; at < end;) {
        size_t e = line_end(m, at, end);
        if (e - at >= 4 && !strncasecmp(m + at, "Bcc:", 4)) {
            size_t stop = e + 1; while (stop < end && wsp(m[stop])) stop = line_end(m, stop, end) + 1;
            if (stop > len) stop = len;
            memmove(m + at, m + stop, len - stop); len -= stop - at; end -= stop - at; continue;
        }
        at = e + 1;
    }
    return len;
}
void mime_reply_subject(const char *subject, const char *prefix, char *out, size_t cap)
{
    size_t pl = strlen(prefix);
    while (*subject == ' ') subject++;
    if (!strncasecmp(subject, prefix, pl) || (!strcmp(prefix, "Fw: ") && !strncasecmp(subject, "Fwd: ", 5))) snprintf(out, cap, "%s", subject);
    else snprintf(out, cap, "%s%s", prefix, subject);
}
int mime_quote(const char *text, const char *author, char **out)
{
    struct buf b = {0};
    puts_(&b, "\n\n----- Original Message -----\nFrom: "); puts_(&b, author ? author : ""); puts_(&b, "\n");
    for (const char *p = text; *p;) {
        const char *e = strchr(p, '\n'); size_t n = e ? (size_t)(e - p) : strlen(p);
        puts_(&b, n && p[0] == '>' ? ">" : "> "); put(&b, p, n); puts_(&b, "\n");
        p += n + (e ? 1 : 0);
    }
    if (b.error) { free(b.data); return b.error; }
    *out = b.data; return 0;
}
