/* SPDX-License-Identifier: MIT
 * Windows Address Book records and interchange (NW-9).
 * Sources: Microsoft "Windows Address Book" API reference (property tags of
 * IMailUser, PR_CONTACT_EMAIL_ADDRESSES), MS-OXPROPS (MAPI property IDs and
 * types), the .wab file layout as documented by libwab (pboettch/libwab,
 * libwab.h/libwab.c: 16-byte signature, table descriptors, index table type
 * 4000, record header, tag list and per-record property heap; GPL program
 * used as a format description only, no code copied), PRONOM fmt/1255
 * (signature 9CCBCB8D1375D211915800C04F7956A4), RFC 2425/2426 and the
 * versit vCard 2.1 specification, RFC 2849 (LDIF), RFC 4519 (attribute
 * names), RFC 4180 (CSV). */
#include "wab.h"
#include "mime.h"
#include <errno.h>
#ifdef __CIUKIOS__
#include <ciuki/abi.h>   /* EPROTO and the other network errno values of the ABI */
#endif
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

const char *const wab_field_keys[WAB_FIELDS] = {   /* l10n-ignore: stored keys */
    "first", "last", "middle", "nick", "company", "title", "dept", "emails", "bphone", "hphone", "mobile", "fax", "pager",
    "hstreet", "hcity", "hregion", "hpostal", "hcountry", "wstreet", "wcity", "wregion", "wpostal", "wcountry", "hpage", "wpage", "notes"};

static void copy(char *dst, size_t cap, const char *s, size_t n)
{
    if (!cap) return;
    if (n >= cap) { n = cap - 1; while (n && ((unsigned char)s[n] & 0xc0) == 0x80) n--; }   /* never cut a UTF-8 sequence */
    memcpy(dst, s, n); dst[n] = 0;
}
static void set(char *dst, size_t cap, const char *s) { copy(dst, cap, s, strlen(s)); }
/* Single-line text: controls become spaces, except newlines in notes. */
static void clean(char *s, int keep_newlines)
{
    for (unsigned char *p = (void *)s; *p; p++) if (*p < 32 || *p == 127) { if (!(keep_newlines && *p == '\n')) *p = ' '; }
}
void wab_from_people(const struct people_contact *p, struct wab_contact *w)
{
    memset(w, 0, sizeof(*w));
    set(w->display, sizeof(w->display), p->name); set(w->email, sizeof(w->email), p->email);
    for (const char *s = p->extra; *s;) {
        const char *end = strchr(s, '\t'); size_t n = end ? (size_t)(end - s) : strlen(s);
        const char *eq = memchr(s, '=', n);
        for (unsigned f = 0; eq && f < WAB_FIELDS; f++) {
            size_t kl = strlen(wab_field_keys[f]);
            if (kl != (size_t)(eq - s) || strncmp(s, wab_field_keys[f], kl)) continue;
            size_t o = 0;
            for (const char *v = eq + 1; v < s + n && o + 1 < WAB_VALUE; v++) {
                if (*v == '\\' && v + 1 < s + n) { v++; w->field[f][o++] = *v == 'n' ? '\n' : *v == 't' ? ' ' : *v; }
                else w->field[f][o++] = *v;
            }
            w->field[f][o] = 0;
        }
        s += n + (end ? 1 : 0);
    }
    if (p->phone[0] && !w->field[WAB_BUSINESS_PHONE][0] && !w->field[WAB_HOME_PHONE][0] && !w->field[WAB_MOBILE][0])
        set(w->field[WAB_BUSINESS_PHONE], WAB_VALUE, p->phone);
}
const char *wab_main_phone(const struct wab_contact *w)
{ return w->field[WAB_BUSINESS_PHONE][0] ? w->field[WAB_BUSINESS_PHONE] : w->field[WAB_HOME_PHONE][0] ? w->field[WAB_HOME_PHONE] : w->field[WAB_MOBILE]; }
int wab_to_people(const struct wab_contact *w, struct people_contact *p)
{
    memset(p, 0, sizeof(*p));
    char name[96]; set(name, sizeof(name), w->display);
    if (!name[0] && (w->field[WAB_FIRST][0] || w->field[WAB_LAST][0]))
        snprintf(name, sizeof(name), "%s%s%s", w->field[WAB_FIRST], w->field[WAB_FIRST][0] && w->field[WAB_LAST][0] ? " " : "", w->field[WAB_LAST]);
    if (!name[0]) set(name, sizeof(name), w->field[WAB_NICKNAME][0] ? w->field[WAB_NICKNAME] : w->email);
    clean(name, 0); while (name[0] == ' ') memmove(name, name + 1, strlen(name));
    if (!name[0]) return -EINVAL;
    strcpy(p->name, name); set(p->email, sizeof(p->email), w->email); clean(p->email, 0);
    set(p->phone, sizeof(p->phone), wab_main_phone(w)); clean(p->phone, 0);
    size_t o = 0;
    for (unsigned f = 0; f < WAB_FIELDS; f++) {
        if (!w->field[f][0]) continue;
        char value[WAB_VALUE * 2]; size_t v = 0;
        for (const unsigned char *s = (const void *)w->field[f]; *s && v + 2 < sizeof(value); s++) {
            if (*s == '\\') { value[v++] = '\\'; value[v++] = '\\'; }
            else if (*s == '\n') { value[v++] = '\\'; value[v++] = 'n'; }
            else if (*s == '\r') continue;
            else value[v++] = *s < 32 || *s == 127 ? ' ' : (char)*s;
        }
        value[v] = 0;
        while (v && value[v - 1] == ' ') value[--v] = 0;
        if (!v) continue;
        int n = snprintf(p->extra + o, sizeof(p->extra) - o, "%s%s=%s", o ? "\t" : "", wab_field_keys[f], value);
        if (n < 0 || (size_t)n >= sizeof(p->extra) - o) return -E2BIG;
        o += (size_t)n;
    }
    return 0;
}

/* ---- the binary .wab file ---- */
static const unsigned char WAB_SIGNATURE[16] = {0x9c, 0xcb, 0xcb, 0x8d, 0x13, 0x75, 0xd2, 0x11, 0x91, 0x58, 0x00, 0xc0, 0x4f, 0x79, 0x56, 0xa4};
static uint32_t le32(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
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
        char b[4]; size_t k;
        if (cp < 0x80) { b[0] = (char)cp; k = 1; }
        else if (cp < 0x800) { b[0] = (char)(0xc0 | cp >> 6); b[1] = (char)(0x80 | (cp & 63)); k = 2; }
        else if (cp < 0x10000) { b[0] = (char)(0xe0 | cp >> 12); b[1] = (char)(0x80 | ((cp >> 6) & 63)); b[2] = (char)(0x80 | (cp & 63)); k = 3; }
        else { b[0] = (char)(0xf0 | cp >> 18); b[1] = (char)(0x80 | ((cp >> 12) & 63)); b[2] = (char)(0x80 | ((cp >> 6) & 63)); b[3] = (char)(0x80 | (cp & 63)); k = 4; }
        if (o + k >= cap) break;
        memcpy(out + o, b, k); o += k;
    }
    out[o] = 0;
}
static void wab_string(uint32_t type, const unsigned char *d, size_t n, char *out, size_t cap)
{
    if (type == 0x001f) utf16(d, n, out, cap);
    else { size_t len = strnlen((const char *)d, n); if (mime_charset_utf8("windows-1252", (const char *)d, len, out, cap)) out[0] = 0; }
    clean(out, 1);
}
static int property_field(uint32_t id)
{
    static const struct { uint16_t id; uint8_t field; } map[] = {
        {0x3a06, WAB_FIRST}, {0x3a11, WAB_LAST}, {0x3a44, WAB_MIDDLE}, {0x3a4f, WAB_NICKNAME}, {0x3a16, WAB_COMPANY},
        {0x3a17, WAB_TITLE}, {0x3a18, WAB_DEPARTMENT}, {0x3a08, WAB_BUSINESS_PHONE}, {0x3a09, WAB_HOME_PHONE},
        {0x3a1c, WAB_MOBILE}, {0x3a24, WAB_FAX}, {0x3a21, WAB_PAGER}, {0x3a5d, WAB_HOME_STREET}, {0x3a59, WAB_HOME_CITY},
        {0x3a5c, WAB_HOME_REGION}, {0x3a5b, WAB_HOME_POSTAL}, {0x3a5a, WAB_HOME_COUNTRY}, {0x3a29, WAB_WORK_STREET},
        {0x3a27, WAB_WORK_CITY}, {0x3a28, WAB_WORK_REGION}, {0x3a2a, WAB_WORK_POSTAL}, {0x3a26, WAB_WORK_COUNTRY},
        {0x3a50, WAB_HOME_PAGE}, {0x3a51, WAB_WORK_PAGE}, {0x3004, WAB_NOTES}};
    for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); i++) if (map[i].id == id) return map[i].field;
    return -1;
}
static void add_email(struct wab_contact *w, const char *address)
{
    if (!address[0] || !strchr(address, '@') || !strcasecmp(address, w->email)) return;
    if (!w->email[0]) { set(w->email, sizeof(w->email), address); return; }
    char *list = w->field[WAB_EMAILS]; size_t used = strlen(list), n = strlen(address);
    if (strstr(list, address)) return;
    if (used + n + 2 < WAB_VALUE) { if (used) list[used++] = ';'; memcpy(list + used, address, n + 1); }
}
/* One record at offset; 1 a contact, 0 skipped (deleted, distribution list), -errno malformed. */
static int wab_record(const unsigned char *d, size_t n, size_t at, struct wab_contact *w)
{
    if (at > n || n - at < 32) return -EINVAL;
    const unsigned char *h = d + at;
    uint32_t live = le32(h), ops = le32(h + 12), heap = le32(h + 28);
    if (le32(h + 16) != 0x20 || ops > 1024 || heap > (1u << 20)) return -EINVAL;
    if ((size_t)ops * 4 > n - at - 32 || heap > n - at - 32 - (size_t)ops * 4) return -EINVAL;
    if (live != 1) return 0;
    const unsigned char *tags = h + 32, *p = tags + (size_t)ops * 4, *end = p + heap;
    memset(w, 0, sizeof(*w)); int object = 6;
    char *text = malloc(2048); if (!text) return -ENOMEM;
    int r = 1;
    for (uint32_t i = 0; i < ops && r > 0; i++) {
        uint32_t tag = le32(tags + 4 * i), type = tag & 0xffff, id = tag >> 16;
        if (end - p < 8 || le32(p) != tag) { r = -EINVAL; break; }
        p += 4;
        if (type & 0x1000) {                                   /* multi-valued: count, total length, [length, bytes]... */
            if (end - p < 8) { r = -EINVAL; break; }
            uint32_t count = le32(p), total = le32(p + 4); p += 8;
            if (total > (size_t)(end - p)) { r = -EINVAL; break; }
            const unsigned char *q = p, *stop = p + total;
            for (uint32_t k = 0; k < count && r > 0; k++) {
                if (stop - q < 4) { r = -EINVAL; break; }
                uint32_t len = le32(q); q += 4;
                if (len > (size_t)(stop - q)) { r = -EINVAL; break; }
                if (id == 0x3a56 && (type == 0x101f || type == 0x101e)) { wab_string(type & 0xefff, q, len, text, 2048); add_email(w, text); }
                q += len;
            }
            p = stop; continue;
        }
        uint32_t len = le32(p); p += 4;
        if (len > (size_t)(end - p)) { r = -EINVAL; break; }
        if (id == 0x0ffe && type == 0x0003 && len >= 4) object = (int)le32(p);
        if (type == 0x001e || type == 0x001f) {
            wab_string(type, p, len, text, 2048);
            if (id == 0x3001) { set(w->display, sizeof(w->display), text); clean(w->display, 0); }
            else if (id == 0x3003) add_email(w, text);
            else { int f = property_field(id); if (f >= 0) set(w->field[f], WAB_VALUE, text); if (f >= 0 && f != WAB_NOTES) clean(w->field[f], 0); }
        }
        p += len;
    }
    free(text);
    if (r > 0 && object != 6) r = 0;                           /* MAPI_DISTLIST (8) and others are not contacts */
    return r;
}
int wab_read_binary(const unsigned char *d, size_t n, wab_add_fn add, void *ctx, unsigned *skipped)
{
    if (n < 24 + 6 * 16 || memcmp(d, WAB_SIGNATURE, 16)) return -EINVAL;
    struct wab_contact *w = malloc(sizeof(*w)); if (!w) return -ENOMEM;
    int added = 0, e = 0, index_tables = 0;
    for (unsigned t = 0; t < 6 && !e; t++) {
        const unsigned char *desc = d + 24 + t * 16;
        uint32_t type = le32(desc), offset = le32(desc + 8), count = le32(desc + 12);
        if (type != 4000) continue;
        index_tables++;
        if (offset > n || count > (n - offset) / 8) { e = -EINVAL; break; }
        for (uint32_t i = 0; i < count && !e; i++) {
            uint32_t at = le32(d + offset + 8 * i + 4);
            int r = wab_record(d, n, at, w);
            if (r < 0) { if (r == -ENOMEM) e = r; else if (skipped) ++*skipped; continue; }   /* a damaged record does not stop the import */
            if (!r) { if (skipped) ++*skipped; continue; }
            if ((e = add(ctx, w)) < 0) break;
            e = 0; added++;
        }
    }
    free(w);
    if (!e && !index_tables) e = -EINVAL;
    return e ? e : added;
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
static void vcard_property(struct wab_contact *w, char *line)
{
    char *colon = NULL; int quote = 0;
    for (char *p = line; *p; p++) { if (*p == '"') quote = !quote; else if (*p == ':' && !quote) { colon = p; break; } }
    if (!colon) return;
    *colon = 0; char *value = colon + 1, *name = line, *dot = strchr(name, '.');
    char *semi = strchr(name, ';'); if (dot && (!semi || dot < semi)) name = dot + 1;
    char params[256] = ""; semi = strchr(name, ';');
    if (semi) { *semi = 0; snprintf(params, sizeof(params), ";%s;", semi + 1); for (char *p = params; *p; p++) *p = (char)(*p >= 'a' && *p <= 'z' ? *p - 32 : *p); }
    #define HAS(t) (strstr(params, ";" t ";") || strstr(params, "=" t ";") || strstr(params, "," t ";") || strstr(params, "=" t ",") || strstr(params, "," t ","))
    char charset[32] = "utf-8"; char *cs = strstr(params, "CHARSET=");
    if (cs) { size_t k = 0; for (cs += 8; *cs && *cs != ';' && k + 1 < sizeof(charset); cs++) charset[k++] = *cs; charset[k] = 0; }
    size_t vn = strlen(value); char *raw = malloc(vn + 4), *text = malloc(vn * 3 + 8);
    if (!raw || !text) { free(raw); free(text); return; }
    size_t got;
    if (HAS("QUOTED-PRINTABLE")) got = mime_qp_decode(value, vn, raw, 0);
    else if (HAS("B") || HAS("BASE64")) { free(raw); free(text); return; }   /* photos and keys */
    else { memcpy(raw, value, vn); got = vn; }
    if (mime_charset_utf8(charset, raw, got, text, vn * 3 + 8)) text[0] = 0;
    free(raw);
    for (char *p = name; *p; p++) if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 32);
    char *c[8];
    if (!strcmp(name, "FN")) { components(text, 0, c, 1); set(w->display, sizeof(w->display), c[0]); clean(w->display, 0); }
    else if (!strcmp(name, "N")) {
        unsigned k = components(text, ';', c, 5);
        if (k > 0) set(w->field[WAB_LAST], WAB_VALUE, c[0]);
        if (k > 1) set(w->field[WAB_FIRST], WAB_VALUE, c[1]);
        if (k > 2) set(w->field[WAB_MIDDLE], WAB_VALUE, c[2]);
    } else if (!strcmp(name, "NICKNAME")) { components(text, ',', c, 1); set(w->field[WAB_NICKNAME], WAB_VALUE, c[0]); }
    else if (!strcmp(name, "ORG")) { unsigned k = components(text, ';', c, 2); set(w->field[WAB_COMPANY], WAB_VALUE, c[0]); if (k > 1) set(w->field[WAB_DEPARTMENT], WAB_VALUE, c[1]); }
    else if (!strcmp(name, "TITLE")) { components(text, 0, c, 1); set(w->field[WAB_TITLE], WAB_VALUE, c[0]); }
    else if (!strcmp(name, "NOTE")) { components(text, 0, c, 1); set(w->field[WAB_NOTES], WAB_VALUE, c[0]); }
    else if (!strcmp(name, "EMAIL")) {
        components(text, 0, c, 1);
        if (HAS("PREF") && w->email[0]) { char old[160]; strcpy(old, w->email); set(w->email, sizeof(w->email), c[0]); add_email(w, old); }
        else add_email(w, c[0]);
    } else if (!strcmp(name, "TEL")) {
        components(text, 0, c, 1);
        int f = HAS("CELL") ? WAB_MOBILE : HAS("FAX") ? WAB_FAX : HAS("PAGER") ? WAB_PAGER : HAS("HOME") ? WAB_HOME_PHONE : WAB_BUSINESS_PHONE;
        if (!w->field[f][0]) set(w->field[f], WAB_VALUE, c[0]);
    } else if (!strcmp(name, "ADR")) {
        unsigned k = components(text, ';', c, 7); int work = HAS("WORK");
        for (unsigned i = 2; i < k && i < 7; i++) set(w->field[(work ? WAB_WORK_STREET : WAB_HOME_STREET) + (int)i - 2], WAB_VALUE, c[i]);
    } else if (!strcmp(name, "URL")) { components(text, 0, c, 1); set(w->field[HAS("WORK") ? WAB_WORK_PAGE : WAB_HOME_PAGE], WAB_VALUE, c[0]); }
    #undef HAS
    free(text);
    for (unsigned f = 0; f < WAB_FIELDS; f++) if (f != WAB_NOTES) clean(w->field[f], 0);
}
int wab_read_vcard(const char *s, size_t n, wab_add_fn add, void *ctx)
{
    struct wab_contact *w = malloc(sizeof(*w)); char *line = malloc(16384);
    if (!w || !line) { free(w); free(line); return -ENOMEM; }
    int added = 0, inside = 0, e = 0; size_t used = 0;
    for (size_t at = 0; at < n && !e;) {
        size_t end, next = next_line(s, at, n, &end);
        size_t len = end - at; const char *text = s + at;
        int continuation = used && (text[0] == ' ' || text[0] == '\t');
        if (continuation) { text++; len--; }
        if (!continuation && used) {                          /* a complete logical line */
            line[used] = 0;
            if (!strncasecmp(line, "BEGIN:VCARD", 11)) { memset(w, 0, sizeof(*w)); inside = 1; }
            else if (!strncasecmp(line, "END:VCARD", 9) && inside) { inside = 0; if ((e = add(ctx, w)) < 0) break; e = 0; added++; }
            else if (inside) vcard_property(w, line);
            used = 0;
        }
        if (used + len + 1 < 16384) { memcpy(line + used, text, len); used += len; }
        /* vCard 2.1 quoted-printable soft line break: the value continues on the next physical line. */
        while (used && line[used - 1] == '=' && next < n && strstr(line, "QUOTED-PRINTABLE")) {
            size_t e2, n2 = next_line(s, next, n, &e2);
            if (used + (e2 - next) + 4 < 16384) { memcpy(line + used, "\r\n", 2); memcpy(line + used + 2, s + next, e2 - next); used += 2 + e2 - next; }
            next = n2;
        }
        at = next;
    }
    if (!e && used) { line[used] = 0; if (!strncasecmp(line, "END:VCARD", 9) && inside) { if ((e = add(ctx, w)) >= 0) { e = 0; added++; } } }
    free(w); free(line);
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
    for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); i++) if (!strcasecmp(attribute, map[i].name)) return map[i].field;
    return -1;
}
void wab_attribute(struct wab_contact *w, const char *name, const char *value)
{
    char *v = strdup(value); if (!v) return;
    if (!strcasecmp(name, "cn") || !strcasecmp(name, "displayName")) { if (!w->display[0]) { set(w->display, sizeof(w->display), v); clean(w->display, 0); } }
    else if (!strcasecmp(name, "mail")) { clean(v, 0); add_email(w, v); }
    else { int f = ldif_field(name); if (f >= 0 && !w->field[f][0]) { set(w->field[f], WAB_VALUE, v); if (f != WAB_NOTES) clean(w->field[f], 0); } }
    free(v);
}
static void ldif_attribute(struct wab_contact *w, char *line)
{
    char *colon = strchr(line, ':'); if (!colon || line[0] == '#') return;
    *colon = 0; char *value = colon + 1; int b64 = 0;
    if (*value == ':') { b64 = 1; value++; } else if (*value == '<') return;
    while (*value == ' ') value++;
    char *semi = strchr(line, ';'); if (semi) *semi = 0;      /* attribute options such as ;lang-it */
    size_t vn = strlen(value); char *text = malloc(vn + 4); if (!text) return;
    size_t got = b64 ? mime_base64_decode(value, vn, (unsigned char *)text) : vn;
    if (!b64) memcpy(text, value, vn);
    text[got] = 0;
    char *utf = malloc(got * 3 + 8);
    if (utf && !mime_charset_utf8("utf-8", text, got, utf, got * 3 + 8)) wab_attribute(w, line, utf);
    free(utf); free(text);
}
int wab_read_ldif(const char *s, size_t n, wab_add_fn add, void *ctx)
{
    struct wab_contact *w = malloc(sizeof(*w)); char *line = malloc(16384);
    if (!w || !line) { free(w); free(line); return -ENOMEM; }
    int added = 0, have = 0, e = 0; size_t used = 0;
    memset(w, 0, sizeof(*w));
    for (size_t at = 0; at <= n && !e;) {
        size_t end = at, next = at < n ? next_line(s, at, n, &end) : n + 1;
        size_t len = at < n ? end - at : 0; const char *text = s + at;
        if (at < n && len && text[0] == ' ' && used) { if (used + len < 16384) { memcpy(line + used, text + 1, len - 1); used += len - 1; } at = next; continue; }
        if (used) { line[used] = 0; if (strncasecmp(line, "dn:", 3) && strncasecmp(line, "version:", 8)) ldif_attribute(w, line); have = 1; used = 0; }
        if (!len && have) {                                   /* a blank line ends the record */
            if (w->display[0] || w->email[0]) { if ((e = add(ctx, w)) < 0) break; e = 0; added++; }
            memset(w, 0, sizeof(*w)); have = 0;
        }
        if (len && used + len < 16384) { memcpy(line, text, len); used = len; }
        at = next;
    }
    free(w); free(line);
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
    char *scratch = malloc(n + 64), *header = malloc(n + 64), *fields[64], *names[64];
    struct wab_contact *w = malloc(sizeof(*w));
    if (!scratch || !header || !w) { free(scratch); free(header); free(w); return -ENOMEM; }
    unsigned columns; size_t at = csv_record(s, 0, n, header, names, &columns, 64);
    int map[64], usable = 0, added = 0, e = 0;
    for (unsigned i = 0; i < columns; i++) {
        map[i] = -1;
        if (!strcasecmp(names[i], "Name") || !strcasecmp(names[i], "Display Name")) map[i] = 100;
        else if (!strcasecmp(names[i], "E-mail Address") || !strcasecmp(names[i], "E-mail")) map[i] = 101;
        else for (unsigned f = 0; f < WAB_FIELDS; f++) if (!strcasecmp(names[i], CSV_NAMES[f])) map[i] = (int)f;
        if (map[i] >= 0) usable = 1;
    }
    if (!usable) e = -EINVAL;
    while (!e && at < n) {
        unsigned k; at = csv_record(s, at, n, scratch, fields, &k, 64);
        if (k == 1 && !fields[0][0]) continue;
        memset(w, 0, sizeof(*w));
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
    free(scratch); free(header); free(w);
    return e ? e : added;
}

/* ---- export ---- */
struct out { char *data; size_t used, cap; int error; };
static void out_put(struct out *o, const char *s, size_t n)
{
    if (o->error) return;
    if (o->used + n + 1 > o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 8192; while (cap < o->used + n + 1) cap *= 2;
        if (cap > (64u << 20)) { o->error = -EFBIG; return; }
        char *d = realloc(o->data, cap); if (!d) { o->error = -ENOMEM; return; } o->data = d; o->cap = cap;
    }
    memcpy(o->data + o->used, s, n); o->used += n; o->data[o->used] = 0;
}
static void out_str(struct out *o, const char *s) { out_put(o, s, strlen(s)); }
static int plain_ascii(const char *s) { for (; *s; s++) if ((unsigned char)*s >= 0x80 || *s == '\n') return 0; return 1; }
static void vcard_value(struct out *o, const char *name, const char *const *parts, unsigned count)
{
    int qp = 0; for (unsigned i = 0; i < count; i++) if (!plain_ascii(parts[i])) qp = 1;
    out_str(o, name); if (qp) out_str(o, ";CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE");
    out_str(o, ":"); unsigned column = (unsigned)strlen(name) + 1;
    for (unsigned i = 0; i < count; i++) {
        if (i) { out_str(o, ";"); column++; }
        for (const unsigned char *p = (const void *)parts[i]; *p; p++) {
            char esc[8]; size_t k;
            if (qp && (*p >= 0x80 || *p == '=' || *p == '\n' || *p < 32)) k = (size_t)snprintf(esc, sizeof(esc), *p == '\n' ? "=0D=0A" : "=%02X", *p);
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
        const struct wab_contact *w = &list[i]; const char *const *f = NULL; (void)f;
        out_str(&o, "BEGIN:VCARD\r\nVERSION:2.1\r\n");   /* l10n-ignore: protocol or interchange text */
        const char *name[3] = {w->field[WAB_LAST], w->field[WAB_FIRST], w->field[WAB_MIDDLE]}; vcard_value(&o, "N", name, 3);
        const char *fn = w->display; vcard_value(&o, "FN", &fn, 1);
        struct { const char *tag; int field; } simple[] = {{"NICKNAME", WAB_NICKNAME}, {"TITLE", WAB_TITLE}, {"NOTE", WAB_NOTES},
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
        char extra[WAB_VALUE]; strcpy(extra, w->field[WAB_EMAILS]); char *c[16]; unsigned m = extra[0] ? components(extra, ';', c, 16) : 0;
        for (unsigned j = 0; j < m; j++) { const char *v = c[j]; vcard_value(&o, "EMAIL;INTERNET", &v, 1); }
        out_str(&o, "END:VCARD\r\n");
    }
    if (o.error) { free(o.data); return o.error; }
    if (!o.data) { o.data = calloc(1, 1); if (!o.data) return -ENOMEM; }
    *result = o.data; *n = o.used; return 0;
}
static void ldif_line(struct out *o, const char *attribute, const char *value)
{
    if (!value || !*value) return;
    int safe = (unsigned char)value[0] != ' ' && value[0] != ':' && value[0] != '<';
    for (const unsigned char *p = (const void *)value; *p && safe; p++) if (*p >= 0x80 || *p < 32) safe = 0;
    if (value[strlen(value) - 1] == ' ') safe = 0;
    out_str(o, attribute);
    if (safe) { out_str(o, ": "); out_str(o, value); }
    else {
        size_t n = strlen(value); char *enc = malloc(n / 3 * 4 + 8); if (!enc) { o->error = -ENOMEM; return; }
        static const char B[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; size_t k = 0;
        for (size_t i = 0; i < n; i += 3) {
            unsigned v = (unsigned)(unsigned char)value[i] << 16 | (i + 1 < n ? (unsigned)(unsigned char)value[i + 1] << 8 : 0) | (i + 2 < n ? (unsigned char)value[i + 2] : 0);
            enc[k++] = B[v >> 18]; enc[k++] = B[(v >> 12) & 63]; enc[k++] = i + 1 < n ? B[(v >> 6) & 63] : '='; enc[k++] = i + 2 < n ? B[v & 63] : '=';
        }
        enc[k] = 0; out_str(o, ":: "); out_str(o, enc); free(enc);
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
        const struct wab_contact *w = &list[i]; char dn[400];
        snprintf(dn, sizeof(dn), "cn=%s%s%s", w->display, w->email[0] ? ",mail=" : "", w->email);
        ldif_line(&o, "dn", dn);
        out_str(&o, "objectclass: top\r\nobjectclass: person\r\nobjectclass: organizationalPerson\r\nobjectclass: inetOrgPerson\r\n");   /* l10n-ignore: protocol or interchange text */
        ldif_line(&o, "cn", w->display); ldif_line(&o, "mail", w->email);
        char extra[WAB_VALUE]; strcpy(extra, w->field[WAB_EMAILS]); char *c[16]; unsigned m = extra[0] ? components(extra, ';', c, 16) : 0;
        for (unsigned j = 0; j < m; j++) ldif_line(&o, "mail", c[j]);
        for (unsigned k = 0; k < sizeof(fields) / sizeof(fields[0]); k++) ldif_line(&o, fields[k].attribute, w->field[fields[k].field]);
        out_str(&o, "\r\n");
    }
    if (o.error) { free(o.data); return o.error; }
    if (!o.data) { o.data = calloc(1, 1); if (!o.data) return -ENOMEM; }
    *result = o.data; *n = o.used; return 0;
}
static void csv_field(struct out *o, const char *v, int last)
{
    if (strpbrk(v, ",\"\r\n")) { out_str(o, "\""); for (const char *p = v; *p; p++) { if (*p == '"') out_str(o, "\""); out_put(o, p, 1); } out_str(o, "\""); }   /* l10n-ignore: protocol or interchange text */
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
    if (o.error) { free(o.data); return o.error; }
    *result = o.data; *n = o.used; return 0;
}

/* ---- import/export files ---- */
struct collect { struct people_contact *list; unsigned count, cap, too_long; };
static int collect_add(void *ctx, const struct wab_contact *w)
{
    struct collect *c = ctx;
    if (c->count == c->cap) {
        if (c->cap >= PEOPLE_CONTACTS * 2) { c->too_long++; return 0; }
        unsigned cap = c->cap ? c->cap * 2 : 64; struct people_contact *n = realloc(c->list, cap * sizeof(*n));
        if (!n) return -ENOMEM; c->list = n; c->cap = cap;
    }
    if (wab_to_people(w, &c->list[c->count])) { c->too_long++; return 0; }
    c->count++; return 0;
}
int wab_import_file(const char *directory, const char *path, unsigned *skipped)
{
    *skipped = 0;
    int fd = open(path, O_RDONLY); if (fd < 0) return -errno;
    struct stat st; int e = fstat(fd, &st) ? -errno : !S_ISREG(st.st_mode) ? -EINVAL : st.st_size > (off_t)(32u << 20) ? -EFBIG : 0;
    char *data = e ? NULL : malloc((size_t)st.st_size + 1); if (!e && !data) e = -ENOMEM;
    size_t got = 0;
    while (!e && got < (size_t)st.st_size) { ssize_t r = read(fd, data + got, (size_t)st.st_size - got); if (r < 0 && errno == EINTR) continue; if (r <= 0) e = r ? -errno : -EIO; else got += (size_t)r; }
    close(fd);
    if (e) { free(data); return e; }
    data[got] = 0;
    struct collect c = {0}; unsigned bad = 0; int r;
    if (got >= 16 && !memcmp(data, WAB_SIGNATURE, 16)) r = wab_read_binary((unsigned char *)data, got, collect_add, &c, &bad);
    else if (memchr(data, 0, got)) r = -EINVAL;
    else {
        const char *p = data; if (got >= 3 && !memcmp(p, "\xef\xbb\xbf", 3)) p += 3;
        while (*p == '\r' || *p == '\n' || *p == ' ') p++;
        size_t left = got - (size_t)(p - data);
        if (!strncasecmp(p, "BEGIN:VCARD", 11)) r = wab_read_vcard(p, left, collect_add, &c);
        else if (!strncasecmp(p, "dn:", 3) || !strncasecmp(p, "version:", 8)) r = wab_read_ldif(p, left, collect_add, &c);
        else r = wab_read_csv(p, left, collect_add, &c);
    }
    free(data);
    unsigned added = 0, dup = 0;
    if (r >= 0 && c.count && people_add_many(directory, c.list, c.count, &added, &dup)) r = -errno;
    free(c.list);
    *skipped = bad + c.too_long + dup;
    return r < 0 ? r : (int)added;
}
int wab_export_file(const char *directory, const char *path, int format)
{
    struct people_book *book = malloc(sizeof(*book)); if (!book) return -ENOMEM;
    int e = people_load(directory, book) ? -errno : 0;
    struct wab_contact *list = e ? NULL : calloc(book->count ? book->count : 1, sizeof(*list));
    if (!e && !list) e = -ENOMEM;
    for (unsigned i = 0; !e && i < book->count; i++) wab_from_people(&book->contact[i], &list[i]);
    char *out = NULL; size_t n = 0;
    if (!e) e = format == 1 ? wab_write_vcard(list, book->count, &out, &n) : format == 2 ? wab_write_ldif(list, book->count, &out, &n) : wab_write_csv(list, book->count, &out, &n);
    free(list); free(book);
    if (e) return e;
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600); if (fd < 0) { e = -errno; free(out); return e; }
    for (size_t at = 0; !e && at < n;) { ssize_t w = write(fd, out + at, n - at); if (w < 0 && errno == EINTR) continue; if (w <= 0) e = w ? -errno : -EIO; else at += (size_t)w; }
    if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno;
    if (e) unlink(path);
    free(out); return e;
}

/* ---- composer integration ---- */
static int prefix_of(const char *s, const char *prefix) { return *prefix && !strncasecmp(s, prefix, strlen(prefix)); }
int wab_complete(const struct people_book *book, const char *prefix, char (*out)[256], unsigned cap)
{
    unsigned n = 0; struct wab_contact *w = malloc(sizeof(*w)); if (!w) return -ENOMEM;
    for (unsigned i = 0; i < book->count && n < cap; i++) {
        const struct people_contact *p = &book->contact[i];
        if (!p->email[0]) continue;
        wab_from_people(p, w);
        if (prefix_of(p->name, prefix) || prefix_of(p->email, prefix) || prefix_of(w->field[WAB_NICKNAME], prefix) || prefix_of(w->field[WAB_LAST], prefix))
            snprintf(out[n++], 256, "%s <%s>", p->name, p->email);
    }
    free(w); return (int)n;
}
int wab_resolve(const struct people_book *book, const char *typed, char *out, size_t cap)
{
    size_t o = 0; int unresolved = 0; out[0] = 0;
    for (const char *p = typed; *p;) {
        while (*p == ' ' || *p == ',' || *p == ';') p++;
        if (!*p) break;
        const char *start = p; int quote = 0;
        for (; *p && (quote || (*p != ',' && *p != ';')); p++) if (*p == '"') quote = !quote;
        const char *end = p; while (end > start && end[-1] == ' ') end--;
        char item[256]; copy(item, sizeof(item), start, (size_t)(end - start));
        char resolved[256]; snprintf(resolved, sizeof(resolved), "%s", item);
        if (!strchr(item, '@')) {
            char match[2][256]; int k = wab_complete(book, item, match, 2);
            for (unsigned i = 0; i < book->count; i++) if (!strcasecmp(book->contact[i].name, item) && book->contact[i].email[0]) { snprintf(match[0], 256, "%s <%s>", book->contact[i].name, book->contact[i].email); k = 1; break; }
            if (k == 1) snprintf(resolved, sizeof(resolved), "%s", match[0]); else unresolved = 1;
        }
        int w = snprintf(out + o, cap - o, "%s%s", o ? ", " : "", resolved);
        if (w < 0 || (size_t)w >= cap - o) return -E2BIG;
        o += (size_t)w;
    }
    return unresolved ? -ENOENT : 0;
}
