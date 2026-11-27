/* SPDX-License-Identifier: MIT
 * Windows Address Book interchange formats without libc (NW-9). Moved out of
 * apps/mail/wab.c (fx-gap61 round 3) so wab32.dll reads and writes the same
 * files; behaviour unchanged.
 * Sources: Microsoft "Windows Address Book" API reference (property tags of
 * IMailUser, PR_CONTACT_EMAIL_ADDRESSES), MS-OXPROPS (MAPI property IDs and
 * types), the .wab file layout as documented by libwab (pboettch/libwab,
 * libwab.h/libwab.c: 16-byte signature, table descriptors, index table type
 * 4000, record header, tag list and per-record property heap; GPL program
 * used as a format description only, no code copied), PRONOM fmt/1255
 * (signature 9CCBCB8D1375D211915800C04F7956A4), RFC 2425/2426 and the
 * versit vCard 2.1 specification, RFC 2849 (LDIF), RFC 4519 (attribute
 * names), RFC 4180 (CSV), RFC 2045 6.7/6.8 (quoted-printable, base64). */
#include "wab_format.h"

const char *const wab_field_keys[WAB_FIELDS] = {   /* l10n-ignore: stored keys */
    "first", "last", "middle", "nick", "company", "title", "dept", "emails", "bphone", "hphone", "mobile", "fax", "pager",
    "hstreet", "hcity", "hregion", "hpostal", "hcountry", "wstreet", "wcity", "wregion", "wpostal", "wcountry", "hpage", "wpage", "notes"};
const uint16_t wab_field_property[WAB_FIELDS] = {
    0x3a06, 0x3a11, 0x3a44, 0x3a4f, 0x3a16, 0x3a17, 0x3a18, 0, 0x3a08, 0x3a09, 0x3a1c, 0x3a24, 0x3a21,
    0x3a5d, 0x3a59, 0x3a5c, 0x3a5b, 0x3a5a, 0x3a29, 0x3a27, 0x3a28, 0x3a2a, 0x3a26, 0x3a50, 0x3a51, 0x3004};

/* ---- the few string and memory routines the formats need ---- */
static size_t f_len(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
static size_t f_nlen(const char *s, size_t cap) { size_t n = 0; while (n < cap && s[n]) n++; return n; }
static void f_copy(void *d, const void *s, size_t n) { unsigned char *o = d; const unsigned char *i = s; while (n--) *o++ = *i++; }
static void f_zero(void *d, size_t n) { unsigned char *o = d; while (n--) *o++ = 0; }
static int f_same(const void *a, const void *b, size_t n)
{ const unsigned char *x = a, *y = b; for (size_t i = 0; i < n; i++) if (x[i] != y[i]) return 0; return 1; }
static int f_lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int f_ieq(const char *a, const char *b)
{ while (*a && f_lower((unsigned char)*a) == f_lower((unsigned char)*b)) { a++; b++; } return !*a && !*b; }
static int f_nieq(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) { if (f_lower((unsigned char)a[i]) != f_lower((unsigned char)b[i])) return 0; if (!a[i]) return 1; }
    return 1;
}
static int f_eq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static char *f_chr(const char *s, char c) { for (; *s; s++) if (*s == c) return (char *)s; return c ? 0 : (char *)s; }
static const char *f_str(const char *hay, const char *needle)
{
    size_t n = f_len(needle);
    for (; *hay; hay++) if (f_same(hay, needle, n)) return hay;
    return n ? 0 : hay;
}
static int f_has_any(const char *s, const char *set) { for (; *s; s++) if (f_chr(set, *s) && *s) return 1; return 0; }
static char *f_dup(const char *s) { size_t n = f_len(s); char *d = wab_port_alloc(n + 1); if (d) f_copy(d, s, n + 1); return d; }

static void copy(char *dst, size_t cap, const char *s, size_t n)
{
    if (!cap) return;
    if (n >= cap) { n = cap - 1; while (n && ((unsigned char)s[n] & 0xc0) == 0x80) n--; }   /* never cut a UTF-8 sequence */
    f_copy(dst, s, n); dst[n] = 0;
}
static void set(char *dst, size_t cap, const char *s) { copy(dst, cap, s, f_len(s)); }
/* Single-line text: controls become spaces, except newlines in notes. */
static void clean(char *s, int keep_newlines)
{
    for (unsigned char *p = (void *)s; *p; p++) if (*p < 32 || *p == 127) { if (!(keep_newlines && *p == '\n')) *p = ' '; }
}
const char *wab_main_phone(const struct wab_contact *w)
{ return w->field[WAB_BUSINESS_PHONE][0] ? w->field[WAB_BUSINESS_PHONE] : w->field[WAB_HOME_PHONE][0] ? w->field[WAB_HOME_PHONE] : w->field[WAB_MOBILE]; }

/* ---- codecs (RFC 2045; the same results as apps/mail/mime.c) ---- */
static int b64(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' ? 62 : c == '/' ? 63 : -1;
}
static size_t base64_decode(const char *in, size_t n, unsigned char *out)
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
static int hex(int c) { return c >= '0' && c <= '9' ? c - '0' : f_lower(c) >= 'a' && f_lower(c) <= 'f' ? f_lower(c) - 'a' + 10 : -1; }
static size_t qp_decode(const char *in, size_t n, char *out)
{
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        char c = in[i];
        if (c != '=') {
            if (c == ' ' || c == '\t') {                       /* trailing white space before a line break is padding */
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
    if (cp < 0x10000) { out[0] = (char)(0xe0 | cp >> 12); out[1] = (char)(0x80 | ((cp >> 6) & 63)); out[2] = (char)(0x80 | (cp & 63)); return 3; }
    out[0] = (char)(0xf0 | cp >> 18); out[1] = (char)(0x80 | ((cp >> 12) & 63)); out[2] = (char)(0x80 | ((cp >> 6) & 63)); out[3] = (char)(0x80 | (cp & 63));
    return 4;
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
int wab_charset_builtin(const char *charset, const char *in, size_t n, char *out, size_t cap)
{
    const unsigned char *s = (const void *)in; size_t o = 0;
    int utf8 = !charset || !*charset || f_ieq(charset, "utf-8") || f_ieq(charset, "us-ascii") || f_ieq(charset, "ascii");
    if (utf8 && !valid_utf8(s, n)) utf8 = 0;                  /* mislabelled 8-bit text: show it as windows-1252 */
    int latin9 = charset && (f_ieq(charset, "iso-8859-15") || f_ieq(charset, "latin-9"));
    for (size_t i = 0; i < n; i++) {
        unsigned cp = s[i];
        if (utf8 || cp < 0x80) { if (o + 1 >= cap) return -WAB_E2BIG; out[o++] = (char)cp; continue; }
        if (cp < 0xa0 && charset && f_nieq(charset, "iso-8859-", 9)) cp = 0xfffd;
        else if (cp < 0xa0) cp = cp1252[cp - 0x80];
        if (latin9) { static const unsigned char from[8] = {0xa4, 0xa6, 0xa8, 0xb4, 0xb8, 0xbc, 0xbd, 0xbe};
            static const uint16_t to[8] = {0x20ac, 0x160, 0x161, 0x17d, 0x17e, 0x152, 0x153, 0x178};
            for (int j = 0; j < 8; j++) if (s[i] == from[j]) cp = to[j]; }
        if (o + 4 >= cap) return -WAB_E2BIG;
        o += put_utf8(out + o, cp);
    }
    if (!cap) return -WAB_E2BIG;
    out[o] = 0; return 0;
}

/* ---- the binary .wab file ---- */
/* Layout (libwab libwab.h; Exodus Intelligence, "Analysis of a Heap Buffer-
 * Overflow Vulnerability in Microsoft Windows Address Book", 2021, on
 * wab32.dll's own parser): a 16-byte signature, two dwords, six table
 * descriptors {type, size, offset, count}; type 4000 is the record index
 * (entries {record id, file offset}), type 34000 a text index (entries of
 * 0x40 bytes of UTF-16 and the record id). A record is a 32-byte header
 * {live, 1, record id, property count, 0x20, two dwords, data length}, the
 * property tags, then per property its tag again and the value: a length
 * and the bytes, or for a multi-valued property a count, a total length
 * and the items (length-prefixed for strings and binaries, fixed-size
 * elements for the other types: wab32.dll checks total = count * size).
 * fx-gap61 round 4: distribution lists. libwab (pstwabids.h) names the
 * member property 0x8009 (PR_MAB_MEMBER) and reads each binary item as 24
 * bytes, then UTF-16 name, "SMTP" and address: the one-off entry id of
 * [MS-OXCDATA] 2.2.5.1 (flags, the one-off provider UID, version, flags
 * with MAPI_UNICODE 0x8000, then the three strings). A 4-byte item is read
 * as the record id of a contact in the same file (not documented; the only
 * other form a member can take); any other item is dropped and counted. */
static const unsigned char WAB_SIGNATURE[16] = {0x9c, 0xcb, 0xcb, 0x8d, 0x13, 0x75, 0xd2, 0x11, 0x91, 0x58, 0x00, 0xc0, 0x4f, 0x79, 0x56, 0xa4};
static const unsigned char ONEOFF_UID[16] = {0x81, 0x2b, 0x1f, 0xa4, 0xbe, 0xa3, 0x10, 0x19, 0x9d, 0x6e, 0x00, 0xdd, 0x01, 0x0f, 0x54, 0x02};
#define TYPE_INDEX 4000u
#define TYPE_TEXT 34000u
#define TEXT_ENTRY 0x44u
#define PROP_MEMBERS 0x80091102u
int wab_is_binary(const unsigned char *d, size_t n) { return n >= 16 && f_same(d, WAB_SIGNATURE, 16); }
static uint32_t le32(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(unsigned char *p, uint32_t v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); }
/* UTF-16LE (with surrogates) to UTF-8. */
static void utf16(const unsigned char *s, size_t n, char *out, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; i + 1 < n; i += 2) {
        unsigned cp = (unsigned)s[i] | (unsigned)s[i + 1] << 8;
        if (!cp) break;
        if (cp >= 0xd800 && cp < 0xdc00 && i + 3 < n) {
            unsigned lo = (unsigned)s[i + 2] | (unsigned)s[i + 3] << 8;
            if (lo >= 0xdc00 && lo < 0xe000) { cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00); i += 2; } else cp = 0xfffd;
        } else if (cp >= 0xd800 && cp < 0xe000) cp = 0xfffd;
        char b[4]; size_t k = put_utf8(b, cp);
        if (o + k >= cap) break;
        f_copy(out + o, b, k); o += k;
    }
    out[o] = 0;
}
static void wab_string(uint32_t type, const unsigned char *d, size_t n, char *out, size_t cap)
{
    if (type == 0x001f) utf16(d, n, out, cap);
    else { size_t len = f_nlen((const char *)d, n); if (wab_port_charset("windows-1252", (const char *)d, len, out, cap)) out[0] = 0; }
    clean(out, 1);
}
static int property_field(uint32_t id)
{
    for (unsigned f = 0; f < WAB_FIELDS; f++) if (wab_field_property[f] && wab_field_property[f] == id) return (int)f;
    return -1;
}
static void add_email(struct wab_contact *w, const char *address)
{
    if (!address[0] || !f_chr(address, '@') || f_ieq(address, w->email)) return;
    if (!w->email[0]) { set(w->email, sizeof(w->email), address); return; }
    char *list = w->field[WAB_EMAILS]; size_t used = f_len(list), n = f_len(address);
    if (f_str(list, address)) return;
    if (used + n + 2 < WAB_VALUE) { if (used) list[used++] = ';'; f_copy(list + used, address, n + 1); }
}
/* The element size of a fixed-size multi-valued type, 0 for the length-prefixed ones, -1 unknown. */
static int mv_element(uint32_t type)
{
    switch (type) {
    case 0x101e: case 0x101f: case 0x1102: return 0;
    case 0x1002: return 2;
    case 0x1003: case 0x1004: return 4;
    case 0x1005: case 0x1006: case 0x1007: case 0x1014: case 0x1040: return 8;
    case 0x1048: return 16;
    default: return -1;
    }
}
/* One record as stored: its header fields and its property units. */
struct rec { const unsigned char *h, *tags, *data, *end; uint32_t live, id, ops; size_t size; int object; };
struct unit { uint32_t tag; const unsigned char *at, *value; size_t length, bytes; uint32_t count; };
/* 0 a valid record, -errno malformed. Checks every unit; object is PR_OBJECT_TYPE (6 when absent). */
static int rec_open(const unsigned char *d, size_t n, size_t at, struct rec *r);
static int rec_unit(const struct rec *r, const unsigned char *p, struct unit *u)
{
    if (r->end - p < 8) return -WAB_EINVAL;
    u->at = p; u->tag = le32(p); p += 4;
    uint32_t type = u->tag & 0xffff;
    if (type & 0x1000) {
        int element = mv_element(type);
        if (element < 0 || r->end - p < 8) return -WAB_EINVAL;
        u->count = le32(p); uint32_t total = le32(p + 4); p += 8;
        if (total > (size_t)(r->end - p)) return -WAB_EINVAL;
        if (element) { if ((size_t)u->count * (size_t)element != total) return -WAB_EINVAL; }
        else {
            const unsigned char *q = p, *stop = p + total;
            for (uint32_t k = 0; k < u->count; k++) {
                if (stop - q < 4) return -WAB_EINVAL;
                uint32_t len = le32(q); q += 4;
                if (len > (size_t)(stop - q)) return -WAB_EINVAL;
                q += len;
            }
        }
        u->value = p; u->length = total; u->bytes = 12 + (size_t)total;
        return 0;
    }
    uint32_t len = le32(p); p += 4;
    if (len > (size_t)(r->end - p)) return -WAB_EINVAL;
    u->count = 1; u->value = p; u->length = len; u->bytes = 8 + (size_t)len;
    return 0;
}
static int rec_open(const unsigned char *d, size_t n, size_t at, struct rec *r)
{
    if (at > n || n - at < 32) return -WAB_EINVAL;
    const unsigned char *h = d + at;
    uint32_t ops = le32(h + 12), heap = le32(h + 28);
    if (le32(h + 16) != 0x20 || ops > 1024 || heap > (1u << 20)) return -WAB_EINVAL;
    if ((size_t)ops * 4 > n - at - 32 || heap > n - at - 32 - (size_t)ops * 4) return -WAB_EINVAL;
    r->h = h; r->live = le32(h); r->id = le32(h + 8); r->ops = ops; r->tags = h + 32; r->data = r->tags + (size_t)ops * 4;
    r->end = r->data + heap; r->size = 32 + (size_t)ops * 4 + heap; r->object = 6;
    const unsigned char *p = r->data; struct unit u;
    for (uint32_t i = 0; i < ops; i++) {
        int e = rec_unit(r, p, &u);
        if (e) return e;
        if (u.tag != le32(r->tags + 4 * i)) return -WAB_EINVAL;
        if (u.tag == 0x0ffe0003 && u.length >= 4) r->object = (int)le32(u.value);
        p += u.bytes;
    }
    return 0;
}
/* The contact fields of a record. */
static int rec_contact(const struct rec *r, struct wab_contact *w)
{
    f_zero(w, sizeof(*w));
    char *text = wab_port_alloc(2048); if (!text) return -WAB_ENOMEM;
    const unsigned char *p = r->data; struct unit u;
    for (uint32_t i = 0; i < r->ops; i++, p += u.bytes) {
        (void)rec_unit(r, p, &u);                                /* validated by rec_open */
        uint32_t type = u.tag & 0xffff, id = u.tag >> 16;
        if (type == 0x101f || type == 0x101e) {
            if (id != 0x3a56) continue;
            const unsigned char *q = u.value;
            for (uint32_t k = 0; k < u.count; k++) { uint32_t len = le32(q); q += 4; wab_string(type & 0xefff, q, len, text, 2048); add_email(w, text); q += len; }
            continue;
        }
        if (type != 0x001e && type != 0x001f) continue;
        wab_string(type, u.value, u.length, text, 2048);
        if (id == 0x3001) { set(w->display, sizeof(w->display), text); clean(w->display, 0); }
        else if (id == 0x3003) add_email(w, text);
        else { int f = property_field(id); if (f >= 0) set(w->field[f], WAB_VALUE, text); if (f >= 0 && f != WAB_NOTES) clean(w->field[f], 0); }
    }
    wab_port_free(text);
    return 0;
}
/* A one-off entry id ([MS-OXCDATA] 2.2.5.1) as "Name <address>" (the bare address when the name is it or empty). */
static int oneoff_member(const unsigned char *e, size_t n, char *out, size_t cap)
{
    if (n < 24 || !f_same(e + 4, ONEOFF_UID, 16)) return -1;
    unsigned flags = (unsigned)e[22] | (unsigned)e[23] << 8;
    char part[3][256]; size_t o = 24;
    for (int i = 0; i < 3; i++) {
        size_t start = o;
        if (flags & 0x8000u) { while (o + 1 < n && (e[o] || e[o + 1])) o += 2; if (o + 1 >= n) return -1; utf16(e + start, o - start, part[i], sizeof(part[i])); o += 2; }
        else {
            while (o < n && e[o]) o++;
            if (o >= n || wab_port_charset("windows-1252", (const char *)e + start, o - start, part[i], sizeof(part[i]))) return -1;
            o++;
        }
        clean(part[i], 0);
    }
    if (!part[2][0] || !f_chr(part[2], '@') || f_chr(part[2], '<') || f_chr(part[2], '>')) return -1;
    char *name = part[0]; while (*name == ' ' || *name == '"') name++;
    size_t k = f_len(name); while (k && (name[k - 1] == ' ' || name[k - 1] == '"')) name[--k] = 0;
    size_t need = !k || f_ieq(name, part[2]) ? f_len(part[2]) : k + f_len(part[2]) + 3;
    if (need >= cap || f_chr(name, '<') || f_chr(name, '\t')) return -1;
    if (!k || f_ieq(name, part[2])) set(out, cap, part[2]);
    else { f_copy(out, name, k); out[k] = ' '; out[k + 1] = '<'; f_copy(out + k + 2, part[2], f_len(part[2])); out[need - 1] = '>'; out[need] = 0; }
    return 0;
}
/* The record ids and contacts of the file, for member references. */
struct known { uint32_t id; char member[256]; };
static int rec_list(const struct rec *r, const struct known *known, unsigned nknown, struct wab_list *l)
{
    f_zero(l, sizeof(*l));
    char *text = wab_port_alloc(2048); if (!text) return -WAB_ENOMEM;
    const unsigned char *p = r->data; struct unit u;
    for (uint32_t i = 0; i < r->ops; i++, p += u.bytes) {
        (void)rec_unit(r, p, &u);
        uint32_t type = u.tag & 0xffff, id = u.tag >> 16;
        if (id == 0x3001 && (type == 0x001e || type == 0x001f)) { wab_string(type, u.value, u.length, text, 2048); clean(text, 0); set(l->name, sizeof(l->name), text); }
        if (u.tag != PROP_MEMBERS) continue;
        const unsigned char *q = u.value;
        for (uint32_t k = 0; k < u.count; k++) {
            uint32_t len = le32(q); q += 4;
            char member[256]; int ok = !oneoff_member(q, len, member, sizeof(member));
            if (!ok && len == 4) {
                uint32_t ref = le32(q);
                for (unsigned j = 0; j < nknown && !ok; j++) if (known[j].id == ref && known[j].member[0]) { set(member, sizeof(member), known[j].member); ok = 1; }
            }
            int dup = 0;
            for (unsigned j = 0; ok && j < l->count && !dup; j++) dup = f_ieq(l->member[j], member);
            if (!ok || l->count >= WAB_LIST_MEMBERS) l->dropped++;
            else if (!dup) set(l->member[l->count++], sizeof(l->member[0]), member);
            q += len;
        }
    }
    wab_port_free(text);
    clean(l->name, 0);
    while (l->name[0] == ' ') f_copy(l->name, l->name + 1, f_len(l->name));
    return 0;
}
/* Every index entry of the file, once per record id. */
struct slot { uint32_t id; size_t at; };
static int index_slots(const unsigned char *d, size_t n, struct slot **out, unsigned *count)
{
    *out = 0; *count = 0;
    if (n < 24 + 6 * 16 || !wab_is_binary(d, n)) return -WAB_EINVAL;
    size_t total = 0; int tables = 0;
    for (unsigned t = 0; t < 6; t++) {
        const unsigned char *desc = d + 24 + t * 16;
        if (le32(desc) != TYPE_INDEX) continue;
        uint32_t offset = le32(desc + 8), c = le32(desc + 12);
        if (offset > n || c > (n - offset) / 8) return -WAB_EINVAL;
        total += c; tables++;
    }
    if (!tables) return -WAB_EINVAL;
    struct slot *s = wab_port_alloc((total ? total : 1) * sizeof(*s)); if (!s) return -WAB_ENOMEM;
    unsigned k = 0;
    for (unsigned t = 0; t < 6; t++) {
        const unsigned char *desc = d + 24 + t * 16;
        if (le32(desc) != TYPE_INDEX) continue;
        uint32_t offset = le32(desc + 8), c = le32(desc + 12);
        for (uint32_t i = 0; i < c; i++) {
            uint32_t id = le32(d + offset + 8 * i), at = le32(d + offset + 8 * i + 4); int dup = 0;
            for (unsigned j = 0; j < k && !dup; j++) dup = s[j].id == id && s[j].at == at;
            if (!dup) { s[k].id = id; s[k].at = at; k++; }
        }
    }
    *out = s; *count = k;
    return 0;
}
static int read_records(const unsigned char *d, size_t n, const struct wab_binary_sink *sink, unsigned *skipped, int *added)
{
    struct slot *s; unsigned count;
    int e = index_slots(d, n, &s, &count);
    if (e) return e;
    struct wab_contact *w = wab_port_alloc(sizeof(*w));
    struct wab_list *l = wab_port_alloc(sizeof(*l));
    struct known *known = wab_port_alloc((count ? count : 1) * sizeof(*known));
    unsigned nknown = 0;
    if (!w || !l || !known) e = -WAB_ENOMEM;
    /* Contacts first, so a list can name them; then the lists. */
    for (int pass = 0; pass < 2 && !e; pass++)
        for (unsigned i = 0; i < count && !e; i++) {
            struct rec r;
            if (rec_open(d, n, s[i].at, &r)) { if (!pass && skipped) ++*skipped; continue; }   /* a damaged record does not stop the import */
            r.id = s[i].id;                                       /* the index names the record (libwab reads it so too) */
            if (r.live != 1) { if (!pass && skipped) ++*skipped; continue; }               /* deleted */
            if (!pass && r.object == 6) {
                if ((e = rec_contact(&r, w))) break;
                if (nknown < count) {                            /* a member naming this record: "Name <address>" */
                    char *m = known[nknown].member; size_t a = f_len(w->display), b = f_len(w->email);
                    known[nknown].id = r.id; m[0] = 0;
                    if (b && (!a || f_ieq(w->display, w->email))) set(m, sizeof(known[0].member), w->email);
                    else if (b && a + b + 4 < sizeof(known[0].member) && !f_chr(w->display, '<')) {
                        f_copy(m, w->display, a); m[a] = ' '; m[a + 1] = '<'; f_copy(m + a + 2, w->email, b); m[a + b + 2] = '>'; m[a + b + 3] = 0;
                    }
                    nknown++;
                }
                if ((e = sink->contact(sink->ctx, r.id, w)) < 0) break;
                e = 0; ++*added;
            } else if (pass && r.object == 8) {
                if (!sink->list) { if (skipped) ++*skipped; continue; }
                if ((e = rec_list(&r, known, nknown, l))) break;
                if (!l->name[0]) { if (skipped) ++*skipped; continue; }
                if ((e = sink->list(sink->ctx, r.id, l)) < 0) break;
                e = 0; ++*added;
            } else if (!pass && r.object != 8 && skipped) ++*skipped;                         /* other object types */
        }
    wab_port_free(w); wab_port_free(l); wab_port_free(known); wab_port_free(s);
    return e;
}
int wab_read_binary_records(const unsigned char *d, size_t n, const struct wab_binary_sink *sink, unsigned *skipped)
{
    int added = 0, e = read_records(d, n, sink, skipped, &added);
    return e ? e : added;
}
struct plain { wab_add_fn add; void *ctx; };
static int plain_contact(void *ctx, uint32_t id, const struct wab_contact *w) { (void)id; struct plain *p = ctx; return p->add(p->ctx, w); }
int wab_read_binary(const unsigned char *d, size_t n, wab_add_fn add, void *ctx, unsigned *skipped)
{
    struct plain p = {add, ctx};
    struct wab_binary_sink sink = {&p, plain_contact, 0};
    return wab_read_binary_records(d, n, &sink, skipped);
}

/* ---- writing a binary .wab file (fx-gap61 round 4) ---- */
/* A growing output buffer. */
struct obuf { unsigned char *p; size_t n, cap; int bad; };
static void ob_need(struct obuf *o, size_t more)
{
    if (o->bad || o->n + more <= o->cap) return;
    size_t cap = o->cap ? o->cap : 4096;
    while (cap < o->n + more) { if (cap > (64u << 20)) { o->bad = WAB_EFBIG; return; } cap *= 2; }
    unsigned char *p = wab_port_alloc(cap);
    if (!p) { o->bad = WAB_ENOMEM; return; }
    if (o->n) f_copy(p, o->p, o->n);
    wab_port_free(o->p); o->p = p; o->cap = cap;
}
static void ob_bytes(struct obuf *o, const void *s, size_t n) { ob_need(o, n); if (!o->bad) { f_copy(o->p + o->n, s, n); o->n += n; } }
static void ob_u32(struct obuf *o, uint32_t v) { unsigned char b[4]; put32(b, v); ob_bytes(o, b, 4); }
/* UTF-8 to UTF-16LE with a terminating NUL (at most units - 1 code units when units is not 0). */
static void ob_utf16(struct obuf *o, const char *s, size_t units)
{
    size_t used = 0;
    for (const unsigned char *p = (const void *)s; *p && (!units || used + 1 < units);) {
        unsigned cp = *p, k = cp < 0x80 ? 0 : (cp & 0xe0) == 0xc0 ? 1 : (cp & 0xf0) == 0xe0 ? 2 : (cp & 0xf8) == 0xf0 ? 3 : 9;
        if (k == 9) { cp = 0xfffd; k = 0; }
        else { cp &= k ? 0x3fu >> k : 0x7f; for (unsigned j = 1; j <= k; j++) { if ((p[j] & 0xc0) != 0x80) { cp = 0xfffd; k = j - 1; break; } cp = cp << 6 | (p[j] & 63u); } }
        p += k + 1;
        if (cp >= 0x10000) {
            if (units && used + 2 >= units) break;
            unsigned v = cp - 0x10000; unsigned char b[4] = {(unsigned char)(0xd800 + (v >> 10)), (unsigned char)((0xd800 + (v >> 10)) >> 8),
                                                            (unsigned char)(0xdc00 + (v & 1023)), (unsigned char)((0xdc00 + (v & 1023)) >> 8)};
            ob_bytes(o, b, 4); used += 2;
        } else { unsigned char b[2] = {(unsigned char)cp, (unsigned char)(cp >> 8)}; ob_bytes(o, b, 2); used++; }
    }
    unsigned char z[2] = {0, 0};
    ob_bytes(o, z, 2); used++;
    while (units && used < units) { ob_bytes(o, z, 2); used++; }
}
/* A record's property: tags and data are written side by side. */
struct rbuild { struct obuf tags, data; uint32_t ops; };
static void rb_text(struct rbuild *b, uint32_t id, const char *s)
{
    if (!s || !s[0]) return;
    uint32_t tag = id << 16 | 0x001f;
    ob_u32(&b->tags, tag); ob_u32(&b->data, tag);
    size_t at = b->data.n; ob_u32(&b->data, 0); ob_utf16(&b->data, s, 0);
    if (!b->data.bad) put32(b->data.p + at, (uint32_t)(b->data.n - at - 4));
    b->ops++;
}
static void rb_long(struct rbuild *b, uint32_t id, uint32_t v)
{ uint32_t tag = id << 16 | 0x0003; ob_u32(&b->tags, tag); ob_u32(&b->data, tag); ob_u32(&b->data, 4); ob_u32(&b->data, v); b->ops++; }
/* A multi-valued property of n items: begin writes the header, each item its length and bytes. */
static size_t rb_mv_begin(struct rbuild *b, uint32_t tag, uint32_t count)
{ ob_u32(&b->tags, tag); ob_u32(&b->data, tag); ob_u32(&b->data, count); size_t at = b->data.n; ob_u32(&b->data, 0); b->ops++; return at; }
static void rb_mv_end(struct rbuild *b, size_t at) { if (!b->data.bad) put32(b->data.p + at, (uint32_t)(b->data.n - at - 4)); }
static void rb_mv_text(struct rbuild *b, const char *s)
{ size_t at = b->data.n; ob_u32(&b->data, 0); ob_utf16(&b->data, s, 0); if (!b->data.bad) put32(b->data.p + at, (uint32_t)(b->data.n - at - 4)); }
/* A member as a Unicode one-off entry id ("Name <address>" or a bare address). */
static void rb_mv_oneoff(struct rbuild *b, const char *member)
{
    char name[256], address[256];
    const char *lt = f_chr(member, '<'), *gt = lt ? f_chr(lt, '>') : 0;
    if (lt && gt) {
        size_t k = (size_t)(lt - member); while (k && member[k - 1] == ' ') k--;
        size_t s = 0; while (s < k && (member[s] == ' ' || member[s] == '"')) s++;
        while (k > s && member[k - 1] == '"') k--;
        copy(name, sizeof(name), member + s, k - s); copy(address, sizeof(address), lt + 1, (size_t)(gt - lt - 1));
    } else { set(address, sizeof(address), member); set(name, sizeof(name), member); }
    if (!name[0]) set(name, sizeof(name), address);
    size_t at = b->data.n; ob_u32(&b->data, 0);
    static const unsigned char head[8] = {0, 0, 0, 0, 0x01, 0x80, 0, 0};          /* version 0; MAPI_UNICODE | no rich info (0x8001) */
    ob_u32(&b->data, 0); ob_bytes(&b->data, ONEOFF_UID, 16); ob_bytes(&b->data, head + 6, 2); ob_bytes(&b->data, head + 4, 2);
    ob_utf16(&b->data, name, 0); ob_utf16(&b->data, "SMTP", 0); ob_utf16(&b->data, address, 0);
    if (!b->data.bad) put32(b->data.p + at, (uint32_t)(b->data.n - at - 4));
}
/* The property ids a written contact or list owns; other properties of the old record are carried over. */
static int owned(uint32_t id, int list)
{
    if (id == 0x0ffe || id == 0x3001) return 1;
    if (list) return id == 0x8009;
    if (id == 0x3002 || id == 0x3003 || id == 0x3a54 || id == 0x3a55 || id == 0x3a56) return 1;
    return property_field(id) >= 0;
}
static void write_record(struct obuf *out, uint32_t id, const struct wab_contact *w, const struct wab_list *l, const struct rec *old)
{
    struct rbuild b = {{0, 0, 0, 0}, {0, 0, 0, 0}, 0};
    rb_long(&b, 0x0ffe, w ? 6u : 8u);
    rb_text(&b, 0x3001, w ? w->display : l->name);
    if (w) {
        if (w->email[0]) { rb_text(&b, 0x3002, "SMTP"); rb_text(&b, 0x3003, w->email); }
        for (unsigned f = 0; f < WAB_FIELDS; f++) if (wab_field_property[f]) rb_text(&b, wab_field_property[f], w->field[f]);
        const char *more = w->field[WAB_EMAILS];
        if (w->email[0] && more[0]) {
            const char *items[33]; char split[WAB_VALUE]; unsigned k = 0;
            items[k++] = w->email; set(split, sizeof(split), more);
            for (char *p = split; *p && k < 33;) {
                while (*p == ';' || *p == ' ') p++;
                if (!*p) break;
                char *s = p; while (*p && *p != ';') p++;
                char *e = p; while (e > s && e[-1] == ' ') e--;
                char c = *p; *e = 0; if (*s) items[k++] = s; if (c) p++;
            }
            size_t at = rb_mv_begin(&b, 0x3a56101f, k);
            for (unsigned i = 0; i < k; i++) rb_mv_text(&b, items[i]);
            rb_mv_end(&b, at);
            at = rb_mv_begin(&b, 0x3a54101f, k);
            for (unsigned i = 0; i < k; i++) rb_mv_text(&b, "SMTP");
            rb_mv_end(&b, at);
            rb_long(&b, 0x3a55, 0);
        }
    } else if (l->count) {
        size_t at = rb_mv_begin(&b, PROP_MEMBERS, l->count);
        for (unsigned i = 0; i < l->count; i++) rb_mv_oneoff(&b, l->member[i]);
        rb_mv_end(&b, at);
    }
    if (old) {                                             /* properties this format does not model stay as they were */
        const unsigned char *p = old->data; struct unit u;
        for (uint32_t i = 0; i < old->ops; i++, p += u.bytes) {
            (void)rec_unit(old, p, &u);
            if (owned(u.tag >> 16, !w)) continue;
            ob_u32(&b.tags, u.tag); ob_bytes(&b.data, u.at, u.bytes); b.ops++;
        }
    }
    int bad = b.tags.bad ? b.tags.bad : b.data.bad;
    if (!bad) {
        ob_u32(out, 1); ob_u32(out, 1); ob_u32(out, id); ob_u32(out, b.ops); ob_u32(out, 0x20);
        ob_u32(out, (uint32_t)b.data.n); ob_u32(out, (uint32_t)b.data.n); ob_u32(out, (uint32_t)b.data.n);
        ob_bytes(out, b.tags.p, b.tags.n); ob_bytes(out, b.data.p, b.data.n);
    } else if (!out->bad) out->bad = bad;
    wab_port_free(b.tags.p); wab_port_free(b.data.p);
}
static int contact_same(const struct wab_contact *a, const struct wab_contact *b)
{
    if (!f_eq(a->display, b->display) || !f_eq(a->email, b->email)) return 0;
    for (unsigned f = 0; f < WAB_FIELDS; f++) if (!f_eq(a->field[f], b->field[f])) return 0;
    return 1;
}
static int list_same(const struct wab_list *a, const struct wab_list *b)
{
    if (!f_eq(a->name, b->name) || a->count != b->count || b->dropped) return 0;
    for (unsigned i = 0; i < a->count; i++) if (!f_eq(a->member[i], b->member[i])) return 0;
    return 1;
}
/* The text a text index holds for a record: 0 display name, 1 surname, 2 given name, 3 e-mail, 4 nickname. */
static const char *index_text(unsigned which, const struct wab_contact *w, const struct wab_list *l)
{
    if (!w) return which ? "" : l->name;
    return which == 0 ? w->display : which == 1 ? w->field[WAB_LAST] : which == 2 ? w->field[WAB_FIRST] : which == 3 ? w->email : w->field[WAB_NICKNAME];
}
static int text_entry_is(const unsigned char *entry, const char *text)
{
    struct obuf t = {0, 0, 0, 0};
    ob_utf16(&t, text, 0x20);
    int same = !t.bad && t.n == 0x40 && f_same(t.p, entry, 0x40);
    wab_port_free(t.p);
    return same;
}
int wab_write_binary(const unsigned char *old, size_t old_n, const struct wab_binary_object *obj, unsigned count, unsigned char **result, size_t *result_n)
{
    *result = 0; *result_n = 0;
    struct slot *s = 0; unsigned slots = 0;
    if (old && old_n) { int e = index_slots(old, old_n, &s, &slots); if (e) return e; }
    for (unsigned i = 0; i < count; i++) {
        if (!obj[i].id || (!obj[i].contact == !obj[i].list)) { wab_port_free(s); return -WAB_EINVAL; }
        for (unsigned j = 0; j < i; j++) if (obj[j].id == obj[i].id) { wab_port_free(s); return -WAB_EINVAL; }
    }
    /* The six descriptors: the old file's types and sizes, or (a new file) the record index then text
     * indexes of display name, surname, given name, e-mail and nickname. */
    uint32_t type[6], size[6], head1 = (uint32_t)count, head2 = 1; int which[6];
    for (unsigned i = 0; i < count; i++) if (obj[i].id >= head2) head2 = obj[i].id + 1;
    for (unsigned t = 0; t < 6; t++) { type[t] = t ? TYPE_TEXT : TYPE_INDEX; size[t] = t ? TEXT_ENTRY : 8; which[t] = t ? (int)t - 1 : -1; }
    struct wab_contact *w = wab_port_alloc(sizeof(*w)); struct wab_list *l = wab_port_alloc(sizeof(*l));
    if (!w || !l) { wab_port_free(w); wab_port_free(l); wab_port_free(s); return -WAB_ENOMEM; }
    if (old && old_n) {
        /* The two header dwords are not documented: kept, except that a value that was the old file's
         * live record count follows the new count and one above every old record id stays above every id. */
        uint32_t live = 0, top = 0, new_top = 0;
        for (unsigned j = 0; j < slots; j++) { struct rec r; if (!rec_open(old, old_n, s[j].at, &r) && r.live == 1) live++; if (s[j].id > top) top = s[j].id; }
        for (unsigned i = 0; i < count; i++) if (obj[i].id > new_top) new_top = obj[i].id;
        uint32_t o1 = le32(old + 16), o2 = le32(old + 20);
        head1 = o1 == live ? (uint32_t)count : o1;
        head2 = o2 > top && o2 <= new_top ? new_top + 1 : o2;
        for (unsigned t = 0; t < 6; t++) {
            const unsigned char *desc = old + 24 + t * 16;
            type[t] = le32(desc); size[t] = le32(desc + 4); which[t] = -1;
            if (type[t] != TYPE_TEXT) continue;
            /* Which property a text index holds: the one every sampled entry matches. */
            uint32_t offset = le32(desc + 8), c = le32(desc + 12);
            if (offset > old_n || c > (old_n - offset) / TEXT_ENTRY) continue;
            for (unsigned k = 0; k < 5 && which[t] < 0; k++) {
                unsigned matched = 0, tried = 0;
                for (uint32_t i = 0; i < c && tried < 8; i++) {
                    const unsigned char *entry = old + offset + (size_t)i * TEXT_ENTRY; uint32_t id = le32(entry + 0x40);
                    for (unsigned j = 0; j < slots; j++) {
                        struct rec r;
                        if (s[j].id != id || rec_open(old, old_n, s[j].at, &r) || r.live != 1) continue;
                        if (r.object == 6 && !rec_contact(&r, w)) { tried++; matched += text_entry_is(entry, index_text(k, w, 0)); }
                        else if (r.object == 8 && !rec_list(&r, 0, 0, l)) { tried++; matched += text_entry_is(entry, index_text(k, 0, l)); }
                        break;
                    }
                }
                if (tried && matched == tried) which[t] = (int)k;
            }
        }
    }
    struct obuf out = {0, 0, 0, 0};
    unsigned char header[24 + 6 * 16];
    f_zero(header, sizeof(header)); f_copy(header, WAB_SIGNATURE, 16); put32(header + 16, head1); put32(header + 20, head2);
    ob_bytes(&out, header, sizeof(header));
    /* Records, then the tables that point at them. */
    size_t *at = wab_port_alloc((count ? count : 1) * sizeof(size_t));
    if (!at) out.bad = WAB_ENOMEM;
    for (unsigned i = 0; i < count && !out.bad; i++) {
        struct rec r; const struct rec *old_rec = 0;
        for (unsigned j = 0; j < slots && !old_rec; j++)
            if (s[j].id == obj[i].id && !rec_open(old, old_n, s[j].at, &r) && r.id == obj[i].id && r.live == 1 && r.object == (obj[i].contact ? 6 : 8)) old_rec = &r;
        at[i] = out.n;
        int same = 0;
        if (old_rec && obj[i].contact) same = !rec_contact(old_rec, w) && contact_same(obj[i].contact, w);
        else if (old_rec) same = !rec_list(old_rec, 0, 0, l) && list_same(obj[i].list, l);
        if (same) ob_bytes(&out, old_rec->h, old_rec->size);       /* unchanged: the record as Windows wrote it */
        else write_record(&out, obj[i].id, obj[i].contact, obj[i].list, old_rec);
    }
    uint32_t offset[6] = {0}, entries[6] = {0};
    for (unsigned t = 0; t < 6 && !out.bad; t++) {
        offset[t] = (uint32_t)out.n;
        if (type[t] == TYPE_INDEX) {
            /* in record id order */
            for (uint32_t last = 0;;) {
                unsigned pick = count; for (unsigned i = 0; i < count; i++) if (obj[i].id > last && (pick == count || obj[i].id < obj[pick].id)) pick = i;
                if (pick == count) break;
                ob_u32(&out, obj[pick].id); ob_u32(&out, (uint32_t)at[pick]); entries[t]++; last = obj[pick].id;
            }
        } else if (type[t] == TYPE_TEXT && which[t] >= 0) {
            for (unsigned i = 0; i < count; i++) {
                const char *text = index_text((unsigned)which[t], obj[i].contact, obj[i].list);
                if (!text[0]) continue;
                ob_utf16(&out, text, 0x20); ob_u32(&out, obj[i].id); entries[t]++;
            }
        }
    }
    wab_port_free(at); wab_port_free(w); wab_port_free(l); wab_port_free(s);
    if (out.bad) { wab_port_free(out.p); return -out.bad; }
    for (unsigned t = 0; t < 6; t++) {
        unsigned char *desc = out.p + 24 + t * 16;
        int known_type = type[t] == TYPE_INDEX || (type[t] == TYPE_TEXT && which[t] >= 0);
        put32(desc, type[t]); put32(desc + 4, size[t]);
        put32(desc + 8, known_type ? offset[t] : 0); put32(desc + 12, known_type ? entries[t] : 0);   /* an unknown table is emptied */
    }
    *result = out.p; *result_n = out.n;
    return 0;
}

/* ---- vCard 2.1 / 3.0 ---- */
static size_t next_line(const char *s, size_t at, size_t n, size_t *end)
{
    size_t e = at; while (e < n && s[e] != '\n') e++;
    *end = e > at && s[e - 1] == '\r' ? e - 1 : e;
    return e < n ? e + 1 : n;
}
/* Splits value on unescaped sep into up to max components, unescaping \, \; \n. */
static unsigned components(char *v, char sep, char **out, unsigned max)
{
    unsigned k = 0; out[k++] = v; char *o = v;
    for (char *p = v; *p; p++) {
        if (*p == '\\' && p[1]) { p++; *o++ = *p == 'n' || *p == 'N' ? '\n' : *p; continue; }
        if (*p == sep && k < max) { *o++ = 0; out[k++] = o; continue; }
        *o++ = *p;
    }
    *o = 0; return k;
}
/* ";<params>;" upper-cased holds the parameter t (bare, TYPE=t, or in a TYPE list). */
static int has_param(const char *params, const char *t)
{
    static const char *const before[3] = {";", "=", ","};
    static const char *const after[2] = {";", ","};
    char probe[48]; size_t n = f_len(t);
    if (n + 3 > sizeof(probe)) return 0;
    for (unsigned b = 0; b < 3; b++)
        for (unsigned a = 0; a < 2; a++) {
            if (b == 0 && a == 1) continue;                    /* ";t," is not a parameter boundary in the original check */
            probe[0] = before[b][0]; f_copy(probe + 1, t, n); probe[n + 1] = after[a][0]; probe[n + 2] = 0;
            if (f_str(params, probe)) return 1;
        }
    return 0;
}
static void vcard_property(struct wab_contact *w, char *line)
{
    char *colon = 0; int quote = 0;
    for (char *p = line; *p; p++) { if (*p == '"') quote = !quote; else if (*p == ':' && !quote) { colon = p; break; } }
    if (!colon) return;
    *colon = 0; char *value = colon + 1, *name = line, *dot = f_chr(name, '.');
    char *semi = f_chr(name, ';'); if (dot && (!semi || dot < semi)) name = dot + 1;
    char params[256] = ""; semi = f_chr(name, ';');
    if (semi) {
        *semi = 0; size_t k = 0; params[k++] = ';';
        for (const char *p = semi + 1; *p && k + 2 < sizeof(params); p++) params[k++] = *p;
        params[k++] = ';'; params[k] = 0;
        for (char *p = params; *p; p++) *p = (char)(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
    }
    char charset[32] = "utf-8"; const char *cs = f_str(params, "CHARSET=");
    if (cs) { size_t k = 0; for (cs += 8; *cs && *cs != ';' && k + 1 < sizeof(charset); cs++) charset[k++] = *cs; charset[k] = 0; }
    size_t vn = f_len(value); char *raw = wab_port_alloc(vn + 4), *text = wab_port_alloc(vn * 3 + 8);
    if (!raw || !text) { wab_port_free(raw); wab_port_free(text); return; }
    size_t got;
    if (has_param(params, "QUOTED-PRINTABLE")) got = qp_decode(value, vn, raw);
    else if (has_param(params, "B") || has_param(params, "BASE64")) { wab_port_free(raw); wab_port_free(text); return; }   /* photos and keys */
    else { f_copy(raw, value, vn); got = vn; }
    if (wab_port_charset(charset, raw, got, text, vn * 3 + 8)) text[0] = 0;
    wab_port_free(raw);
    for (char *p = name; *p; p++) if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 32);
    char *c[8];
    if (f_eq(name, "FN")) { components(text, 0, c, 1); set(w->display, sizeof(w->display), c[0]); clean(w->display, 0); }
    else if (f_eq(name, "N")) {
        unsigned k = components(text, ';', c, 5);
        if (k > 0) set(w->field[WAB_LAST], WAB_VALUE, c[0]);
        if (k > 1) set(w->field[WAB_FIRST], WAB_VALUE, c[1]);
        if (k > 2) set(w->field[WAB_MIDDLE], WAB_VALUE, c[2]);
    } else if (f_eq(name, "NICKNAME")) { components(text, ',', c, 1); set(w->field[WAB_NICKNAME], WAB_VALUE, c[0]); }
    else if (f_eq(name, "ORG")) { unsigned k = components(text, ';', c, 2); set(w->field[WAB_COMPANY], WAB_VALUE, c[0]); if (k > 1) set(w->field[WAB_DEPARTMENT], WAB_VALUE, c[1]); }
    else if (f_eq(name, "TITLE")) { components(text, 0, c, 1); set(w->field[WAB_TITLE], WAB_VALUE, c[0]); }
    else if (f_eq(name, "NOTE")) { components(text, 0, c, 1); set(w->field[WAB_NOTES], WAB_VALUE, c[0]); }
    else if (f_eq(name, "EMAIL")) {
        components(text, 0, c, 1);
        if (has_param(params, "PREF") && w->email[0]) { char old[160]; set(old, sizeof(old), w->email); set(w->email, sizeof(w->email), c[0]); add_email(w, old); }
        else add_email(w, c[0]);
    } else if (f_eq(name, "TEL")) {
        components(text, 0, c, 1);
        int f = has_param(params, "CELL") ? WAB_MOBILE : has_param(params, "FAX") ? WAB_FAX : has_param(params, "PAGER") ? WAB_PAGER
              : has_param(params, "HOME") ? WAB_HOME_PHONE : WAB_BUSINESS_PHONE;
        if (!w->field[f][0]) set(w->field[f], WAB_VALUE, c[0]);
    } else if (f_eq(name, "ADR")) {
        unsigned k = components(text, ';', c, 7); int work = has_param(params, "WORK");
        for (unsigned i = 2; i < k && i < 7; i++) set(w->field[(work ? WAB_WORK_STREET : WAB_HOME_STREET) + (int)i - 2], WAB_VALUE, c[i]);
    } else if (f_eq(name, "URL")) { components(text, 0, c, 1); set(w->field[has_param(params, "WORK") ? WAB_WORK_PAGE : WAB_HOME_PAGE], WAB_VALUE, c[0]); }
    wab_port_free(text);
    for (unsigned f = 0; f < WAB_FIELDS; f++) if (f != WAB_NOTES) clean(w->field[f], 0);
}
int wab_read_vcard(const char *s, size_t n, wab_add_fn add, void *ctx)
{
    struct wab_contact *w = wab_port_alloc(sizeof(*w)); char *line = wab_port_alloc(16384);
    if (!w || !line) { wab_port_free(w); wab_port_free(line); return -WAB_ENOMEM; }
    int added = 0, inside = 0, e = 0; size_t used = 0;
    for (size_t at = 0; at < n && !e;) {
        size_t end, next = next_line(s, at, n, &end);
        size_t len = end - at; const char *text = s + at;
        int continuation = used && len && (text[0] == ' ' || text[0] == '\t');
        if (continuation) { text++; len--; }
        if (!continuation && used) {                          /* a complete logical line */
            line[used] = 0;
            if (f_nieq(line, "BEGIN:VCARD", 11)) { f_zero(w, sizeof(*w)); inside = 1; }
            else if (f_nieq(line, "END:VCARD", 9) && inside) { inside = 0; if ((e = add(ctx, w)) < 0) break; e = 0; added++; }
            else if (inside) vcard_property(w, line);
            used = 0;
        }
        if (used + len + 1 < 16384) { f_copy(line + used, text, len); used += len; }
        /* vCard 2.1 quoted-printable soft line break: the value continues on the next physical line. */
        while (used && line[used - 1] == '=' && next < n) {
            line[used] = 0;
            if (!f_str(line, "QUOTED-PRINTABLE")) break;
            size_t e2, n2 = next_line(s, next, n, &e2);
            if (used + (e2 - next) + 4 < 16384) { f_copy(line + used, "\r\n", 2); f_copy(line + used + 2, s + next, e2 - next); used += 2 + e2 - next; }
            next = n2;
        }
        at = next;
    }
    if (!e && used) { line[used] = 0; if (f_nieq(line, "END:VCARD", 9) && inside) { if ((e = add(ctx, w)) >= 0) { e = 0; added++; } } }
    wab_port_free(w); wab_port_free(line);
    return e ? e : added;
}

/* ---- LDIF (RFC 2849) ---- */
static int ldif_field(const char *attribute)
{
    static const struct { const char *name; int field; } map[] = {   /* l10n-ignore: attribute names */
        {"givenName", WAB_FIRST}, {"sn", WAB_LAST}, {"initials", WAB_MIDDLE}, {"mozillaNickname", WAB_NICKNAME}, {"xmozillanickname", WAB_NICKNAME},
        {"o", WAB_COMPANY}, {"title", WAB_TITLE}, {"ou", WAB_DEPARTMENT}, {"telephoneNumber", WAB_BUSINESS_PHONE}, {"homePhone", WAB_HOME_PHONE},
        {"mobile", WAB_MOBILE}, {"facsimileTelephoneNumber", WAB_FAX}, {"pager", WAB_PAGER}, {"homePostalAddress", WAB_HOME_STREET},
        {"mozillaHomeLocalityName", WAB_HOME_CITY}, {"mozillaHomeState", WAB_HOME_REGION}, {"mozillaHomePostalCode", WAB_HOME_POSTAL},
        {"mozillaHomeCountryName", WAB_HOME_COUNTRY}, {"street", WAB_WORK_STREET}, {"postalAddress", WAB_WORK_STREET}, {"l", WAB_WORK_CITY},
        {"st", WAB_WORK_REGION}, {"postalCode", WAB_WORK_POSTAL}, {"c", WAB_WORK_COUNTRY}, {"countryName", WAB_WORK_COUNTRY},
        {"labeledURI", WAB_HOME_PAGE}, {"mozillaHomeUrl", WAB_HOME_PAGE}, {"workurl", WAB_WORK_PAGE}, {"mozillaWorkUrl", WAB_WORK_PAGE},
        {"description", WAB_NOTES}};
    for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); i++) if (f_ieq(attribute, map[i].name)) return map[i].field;
    return -1;
}
void wab_attribute(struct wab_contact *w, const char *name, const char *value)
{
    char *v = f_dup(value); if (!v) return;
    if (f_ieq(name, "cn") || f_ieq(name, "displayName")) { if (!w->display[0]) { set(w->display, sizeof(w->display), v); clean(w->display, 0); } }
    else if (f_ieq(name, "mail")) { clean(v, 0); add_email(w, v); }
    else { int f = ldif_field(name); if (f >= 0 && !w->field[f][0]) { set(w->field[f], WAB_VALUE, v); if (f != WAB_NOTES) clean(w->field[f], 0); } }
    wab_port_free(v);
}
static void ldif_attribute(struct wab_contact *w, char *line)
{
    char *colon = f_chr(line, ':'); if (!colon || line[0] == '#') return;
    *colon = 0; char *value = colon + 1; int b64v = 0;
    if (*value == ':') { b64v = 1; value++; } else if (*value == '<') return;
    while (*value == ' ') value++;
    char *semi = f_chr(line, ';'); if (semi) *semi = 0;      /* attribute options such as ;lang-it */
    size_t vn = f_len(value); char *text = wab_port_alloc(vn + 4); if (!text) return;
    size_t got = b64v ? base64_decode(value, vn, (unsigned char *)text) : vn;
    if (!b64v) f_copy(text, value, vn);
    text[got] = 0;
    char *utf = wab_port_alloc(got * 3 + 8);
    if (utf && !wab_port_charset("utf-8", text, got, utf, got * 3 + 8)) wab_attribute(w, line, utf);
    wab_port_free(utf); wab_port_free(text);
}
int wab_read_ldif(const char *s, size_t n, wab_add_fn add, void *ctx)
{
    struct wab_contact *w = wab_port_alloc(sizeof(*w)); char *line = wab_port_alloc(16384);
    if (!w || !line) { wab_port_free(w); wab_port_free(line); return -WAB_ENOMEM; }
    int added = 0, have = 0, e = 0; size_t used = 0;
    f_zero(w, sizeof(*w));
    for (size_t at = 0; at <= n && !e;) {
        size_t end = at, next = at < n ? next_line(s, at, n, &end) : n + 1;
        size_t len = at < n ? end - at : 0; const char *text = s + at;
        if (at < n && len && text[0] == ' ' && used) { if (used + len < 16384) { f_copy(line + used, text + 1, len - 1); used += len - 1; } at = next; continue; }
        if (used) { line[used] = 0; if (!f_nieq(line, "dn:", 3) && !f_nieq(line, "version:", 8)) ldif_attribute(w, line); have = 1; used = 0; }
        if (!len && have) {                                   /* a blank line ends the record */
            if (w->display[0] || w->email[0]) { if ((e = add(ctx, w)) < 0) break; e = 0; added++; }
            f_zero(w, sizeof(*w)); have = 0;
        }
        if (len && used + len < 16384) { f_copy(line, text, len); used = len; }
        at = next;
    }
    wab_port_free(w); wab_port_free(line);
    return e ? e : added;
}

/* ---- comma-separated text (the Address Book's "Text File (Comma Separated Values)") ---- */
static const char *const CSV_NAMES[WAB_FIELDS] = {   /* l10n-ignore: interchange column names */
    "First Name", "Last Name", "Middle Name", "Nickname", "Company", "Job Title", "Department", "Additional E-mail Addresses",   /* l10n-ignore: protocol or interchange text */
    "Business Phone", "Home Phone", "Mobile Phone", "Business Fax", "Pager", "Home Street", "Home City", "Home State",   /* l10n-ignore: protocol or interchange text */
    "Home Postal Code", "Home Country/Region", "Business Street", "Business City", "Business State", "Business Postal Code",   /* l10n-ignore: protocol or interchange text */
    "Business Country/Region", "Personal Web Page", "Business Web Page", "Notes"};   /* l10n-ignore: protocol or interchange text */
/* One CSV record; returns the offset after it, fields point into scratch. */
static size_t csv_record(const char *s, size_t at, size_t n, char *scratch, char **fields, unsigned *count, unsigned max)
{
    size_t o = 0; *count = 0; fields[(*count)++] = scratch; int quoted = 0;
    while (at < n) {
        char c = s[at++];
        if (quoted) { if (c == '"') { if (at < n && s[at] == '"') { scratch[o++] = '"'; at++; } else quoted = 0; } else scratch[o++] = c; continue; }   /* l10n-ignore: protocol or interchange text */
        if (c == '"') { quoted = 1; continue; }
        if (c == ',') { scratch[o++] = 0; if (*count < max) fields[(*count)++] = scratch + o; continue; }
        if (c == '\r') continue;
        if (c == '\n') break;
        scratch[o++] = c;
    }
    scratch[o] = 0; return at;
}
int wab_read_csv(const char *s, size_t n, wab_add_fn add, void *ctx)
{
    char *scratch = wab_port_alloc(n + 64), *header = wab_port_alloc(n + 64), *fields[64], *names[64];
    struct wab_contact *w = wab_port_alloc(sizeof(*w));
    if (!scratch || !header || !w) { wab_port_free(scratch); wab_port_free(header); wab_port_free(w); return -WAB_ENOMEM; }
    unsigned columns; size_t at = csv_record(s, 0, n, header, names, &columns, 64);
    int map[64], usable = 0, added = 0, e = 0;
    for (unsigned i = 0; i < columns; i++) {
        map[i] = -1;
        if (f_ieq(names[i], "Name") || f_ieq(names[i], "Display Name")) map[i] = 100;   /* l10n-ignore: interchange column names */
        else if (f_ieq(names[i], "E-mail Address") || f_ieq(names[i], "E-mail")) map[i] = 101;   /* l10n-ignore: interchange column names */
        else for (unsigned f = 0; f < WAB_FIELDS; f++) if (f_ieq(names[i], CSV_NAMES[f])) map[i] = (int)f;
        if (map[i] >= 0) usable = 1;
    }
    if (!usable) e = -WAB_EINVAL;
    while (!e && at < n) {
        unsigned k; at = csv_record(s, at, n, scratch, fields, &k, 64);
        if (k == 1 && !fields[0][0]) continue;
        f_zero(w, sizeof(*w));
        for (unsigned i = 0; i < k && i < columns; i++) {
            if (map[i] == 100) set(w->display, sizeof(w->display), fields[i]);
            else if (map[i] == 101) add_email(w, fields[i]);
            else if (map[i] == WAB_EMAILS) { char *c[16]; unsigned m = components(fields[i], ';', c, 16); for (unsigned j = 0; j < m; j++) add_email(w, c[j]); }
            else if (map[i] >= 0) set(w->field[map[i]], WAB_VALUE, fields[i]);
        }
        clean(w->display, 0); for (unsigned f = 0; f < WAB_FIELDS; f++) if (f != WAB_NOTES) clean(w->field[f], 0);
        if (!w->display[0] && !w->email[0] && !w->field[WAB_FIRST][0] && !w->field[WAB_LAST][0]) continue;
        if ((e = add(ctx, w)) < 0) break;
        e = 0; added++;
    }
    wab_port_free(scratch); wab_port_free(header); wab_port_free(w);
    return e ? e : added;
}

/* ---- export ---- */
struct out { char *data; size_t used, cap; int error; };
static void out_put(struct out *o, const char *s, size_t n)
{
    if (o->error) return;
    if (o->used + n + 1 > o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 8192; while (cap < o->used + n + 1) cap *= 2;
        if (cap > (64u << 20)) { o->error = -WAB_EFBIG; return; }
        char *d = wab_port_alloc(cap); if (!d) { o->error = -WAB_ENOMEM; return; }
        if (o->data) { f_copy(d, o->data, o->used + 1); wab_port_free(o->data); }
        o->data = d; o->cap = cap;
    }
    f_copy(o->data + o->used, s, n); o->used += n; o->data[o->used] = 0;
}
static void out_str(struct out *o, const char *s) { out_put(o, s, f_len(s)); }
static int out_finish(struct out *o, char **result, size_t *n)
{
    if (o->error) { wab_port_free(o->data); return o->error; }
    if (!o->data) { if (!(o->data = wab_port_alloc(1))) return -WAB_ENOMEM; o->data[0] = 0; }
    *result = o->data; *n = o->used; return 0;
}
static int plain_ascii(const char *s) { for (; *s; s++) if ((unsigned char)*s >= 0x80 || *s == '\n') return 0; return 1; }
static void vcard_value(struct out *o, const char *name, const char *const *parts, unsigned count)
{
    static const char HEX[] = "0123456789ABCDEF";
    int qp = 0; for (unsigned i = 0; i < count; i++) if (!plain_ascii(parts[i])) qp = 1;
    out_str(o, name); if (qp) out_str(o, ";CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE");
    out_str(o, ":"); unsigned column = (unsigned)f_len(name) + 1;
    for (unsigned i = 0; i < count; i++) {
        if (i) { out_str(o, ";"); column++; }
        for (const unsigned char *p = (const void *)parts[i]; *p; p++) {
            char esc[8]; size_t k;
            if (qp && *p == '\n') { f_copy(esc, "=0D=0A", 6); k = 6; }
            else if (qp && (*p >= 0x80 || *p == '=' || *p < 32)) { esc[0] = '='; esc[1] = HEX[*p >> 4]; esc[2] = HEX[*p & 15]; k = 3; }
            else if (*p == ';' || *p == '\\') { esc[0] = '\\'; esc[1] = (char)*p; k = 2; }
            else { esc[0] = (char)*p; k = 1; }
            if (qp && column + k > 75) { out_str(o, "=\r\n"); column = 0; }
            out_put(o, esc, k); column += (unsigned)k;
        }
    }
    out_str(o, "\r\n");
}
int wab_write_vcard(const struct wab_contact *list, unsigned count, char **result, size_t *n)
{
    struct out o = {0};
    for (unsigned i = 0; i < count; i++) {
        const struct wab_contact *w = &list[i];
        out_str(&o, "BEGIN:VCARD\r\nVERSION:2.1\r\n");   /* l10n-ignore: protocol or interchange text */
        const char *name[3] = {w->field[WAB_LAST], w->field[WAB_FIRST], w->field[WAB_MIDDLE]}; vcard_value(&o, "N", name, 3);
        const char *fn = w->display; vcard_value(&o, "FN", &fn, 1);
        static const struct { const char *tag; int field; } simple[] = {{"NICKNAME", WAB_NICKNAME}, {"TITLE", WAB_TITLE}, {"NOTE", WAB_NOTES},
            {"TEL;WORK;VOICE", WAB_BUSINESS_PHONE}, {"TEL;HOME;VOICE", WAB_HOME_PHONE}, {"TEL;CELL;VOICE", WAB_MOBILE},
            {"TEL;WORK;FAX", WAB_FAX}, {"TEL;PAGER;VOICE", WAB_PAGER}, {"URL;HOME", WAB_HOME_PAGE}, {"URL;WORK", WAB_WORK_PAGE}};
        for (unsigned k = 0; k < sizeof(simple) / sizeof(simple[0]); k++) if (w->field[simple[k].field][0]) { const char *v = w->field[simple[k].field]; vcard_value(&o, simple[k].tag, &v, 1); }
        if (w->field[WAB_COMPANY][0] || w->field[WAB_DEPARTMENT][0]) { const char *org[2] = {w->field[WAB_COMPANY], w->field[WAB_DEPARTMENT]}; vcard_value(&o, "ORG", org, w->field[WAB_DEPARTMENT][0] ? 2 : 1); }
        for (int work = 0; work < 2; work++) {
            int base = work ? WAB_WORK_STREET : WAB_HOME_STREET, any = 0;
            for (int k = 0; k < 5; k++) any |= w->field[base + k][0] != 0;
            if (!any) continue;
            const char *adr[7] = {"", "", w->field[base], w->field[base + 1], w->field[base + 2], w->field[base + 3], w->field[base + 4]};
            vcard_value(&o, work ? "ADR;WORK" : "ADR;HOME", adr, 7);
        }
        if (w->email[0]) { const char *v = w->email; vcard_value(&o, "EMAIL;PREF;INTERNET", &v, 1); }
        char extra[WAB_VALUE]; set(extra, sizeof(extra), w->field[WAB_EMAILS]); char *c[16]; unsigned m = extra[0] ? components(extra, ';', c, 16) : 0;
        for (unsigned j = 0; j < m; j++) { const char *v = c[j]; vcard_value(&o, "EMAIL;INTERNET", &v, 1); }
        out_str(&o, "END:VCARD\r\n");
    }
    return out_finish(&o, result, n);
}
static void ldif_line(struct out *o, const char *attribute, const char *value)
{
    if (!value || !*value) return;
    int safe = (unsigned char)value[0] != ' ' && value[0] != ':' && value[0] != '<';
    for (const unsigned char *p = (const void *)value; *p && safe; p++) if (*p >= 0x80 || *p < 32) safe = 0;
    if (value[f_len(value) - 1] == ' ') safe = 0;
    out_str(o, attribute);
    if (safe) { out_str(o, ": "); out_str(o, value); }
    else {
        size_t n = f_len(value); char *enc = wab_port_alloc(n / 3 * 4 + 8); if (!enc) { o->error = -WAB_ENOMEM; return; }
        static const char B[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; size_t k = 0;
        for (size_t i = 0; i < n; i += 3) {
            unsigned v = (unsigned)(unsigned char)value[i] << 16 | (i + 1 < n ? (unsigned)(unsigned char)value[i + 1] << 8 : 0) | (i + 2 < n ? (unsigned char)value[i + 2] : 0);
            enc[k++] = B[v >> 18]; enc[k++] = B[(v >> 12) & 63]; enc[k++] = i + 1 < n ? B[(v >> 6) & 63] : '='; enc[k++] = i + 2 < n ? B[v & 63] : '=';
        }
        enc[k] = 0; out_str(o, ":: "); out_str(o, enc); wab_port_free(enc);
    }
    out_str(o, "\r\n");
}
int wab_write_ldif(const struct wab_contact *list, unsigned count, char **result, size_t *n)
{
    struct out o = {0};
    static const struct { const char *attribute; int field; } fields[] = {   /* l10n-ignore: attribute names */
        {"givenName", WAB_FIRST}, {"sn", WAB_LAST}, {"initials", WAB_MIDDLE}, {"mozillaNickname", WAB_NICKNAME}, {"o", WAB_COMPANY},
        {"title", WAB_TITLE}, {"ou", WAB_DEPARTMENT}, {"telephoneNumber", WAB_BUSINESS_PHONE}, {"homePhone", WAB_HOME_PHONE},
        {"mobile", WAB_MOBILE}, {"facsimileTelephoneNumber", WAB_FAX}, {"pager", WAB_PAGER}, {"homePostalAddress", WAB_HOME_STREET},
        {"mozillaHomeLocalityName", WAB_HOME_CITY}, {"mozillaHomeState", WAB_HOME_REGION}, {"mozillaHomePostalCode", WAB_HOME_POSTAL},
        {"mozillaHomeCountryName", WAB_HOME_COUNTRY}, {"street", WAB_WORK_STREET}, {"l", WAB_WORK_CITY}, {"st", WAB_WORK_REGION},
        {"postalCode", WAB_WORK_POSTAL}, {"c", WAB_WORK_COUNTRY}, {"labeledURI", WAB_HOME_PAGE}, {"mozillaWorkUrl", WAB_WORK_PAGE}, {"description", WAB_NOTES}};
    for (unsigned i = 0; i < count; i++) {
        const struct wab_contact *w = &list[i]; char dn[400]; size_t k = 0;
        const char *parts[4] = {"cn=", w->display, w->email[0] ? ",mail=" : "", w->email};
        for (unsigned j = 0; j < 4; j++) for (const char *p = parts[j]; *p && k + 1 < sizeof(dn); p++) dn[k++] = *p;
        dn[k] = 0;
        ldif_line(&o, "dn", dn);
        out_str(&o, "objectclass: top\r\nobjectclass: person\r\nobjectclass: organizationalPerson\r\nobjectclass: inetOrgPerson\r\n");   /* l10n-ignore: protocol or interchange text */
        ldif_line(&o, "cn", w->display); ldif_line(&o, "mail", w->email);
        char extra[WAB_VALUE]; set(extra, sizeof(extra), w->field[WAB_EMAILS]); char *c[16]; unsigned m = extra[0] ? components(extra, ';', c, 16) : 0;
        for (unsigned j = 0; j < m; j++) ldif_line(&o, "mail", c[j]);
        for (unsigned f = 0; f < sizeof(fields) / sizeof(fields[0]); f++) ldif_line(&o, fields[f].attribute, w->field[fields[f].field]);
        out_str(&o, "\r\n");
    }
    return out_finish(&o, result, n);
}
static void csv_field(struct out *o, const char *v, int last)
{
    if (f_has_any(v, ",\"\r\n")) { out_str(o, "\""); for (const char *p = v; *p; p++) { if (*p == '"') out_str(o, "\""); out_put(o, p, 1); } out_str(o, "\""); }   /* l10n-ignore: protocol or interchange text */
    else out_str(o, v);
    out_str(o, last ? "\r\n" : ",");
}
int wab_write_csv(const struct wab_contact *list, unsigned count, char **result, size_t *n)
{
    struct out o = {0};
    csv_field(&o, "Name", 0); csv_field(&o, "E-mail Address", 0);   /* l10n-ignore: protocol or interchange text */
    for (unsigned f = 0; f < WAB_FIELDS; f++) csv_field(&o, CSV_NAMES[f], f + 1 == WAB_FIELDS);
    for (unsigned i = 0; i < count; i++) {
        csv_field(&o, list[i].display, 0); csv_field(&o, list[i].email, 0);
        for (unsigned f = 0; f < WAB_FIELDS; f++) csv_field(&o, list[i].field[f], f + 1 == WAB_FIELDS);
    }
    return out_finish(&o, result, n);
}
