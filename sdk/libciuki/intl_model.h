/* fx-l10n: pure, bounded model of the message catalogs (no I/O, no state).
 * Shared by the runtime (intl_runtime.h), kernel32 and the host tests.
 *
 * Catalog format: GNU MO, little-endian, revision 0, no hash table
 * (https://www.gnu.org/software/gettext/manual/html_node/MO-Files.html).
 * Originals are sorted bytewise, so lookup is a binary search; a context
 * entry is "context\004msgid"; a plural entry's original is
 * "msgid\0plural" and its translation holds nplurals forms separated by
 * NUL. scripts/l10n.py writes these files deterministically.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_INTL_MODEL_H
#define CIUKI_INTL_MODEL_H
#include <stddef.h>
#include <stdint.h>
#define CIM_MAGIC 0x950412deu
#define CIM_MAX_BYTES (1024u * 1024u)       /* one domain's catalog ceiling */
#define CIM_MAX_ENTRIES 16384u
#define CIM_CONTEXT '\004'

static inline uint32_t cim_u32(const uint8_t *p)
{ return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* Language codes: "it", "it_IT", "it-IT", "it_IT.UTF-8", "it_IT@euro" ->
 * 1; "en*", "C", "POSIX" -> 0; anything else -1. */
static inline int cim_language(const char *s)
{
    if (!s || !*s) return -1;
    if ((s[0] == 'C' && !s[1]) || (s[0] == 'C' && s[1] == '.') ) return 0;
    if (s[0] == 'P' && s[1] == 'O' && s[2] == 'S' && s[3] == 'I' && s[4] == 'X' && !s[5]) return 0;
    if (!s[1]) return -1;
    char a = s[0], b = s[1];
    if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
    if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
    char next = s[2];
    if (next && next != '_' && next != '-' && next != '.' && next != '@') return -1;
    if (a == 'i' && b == 't') return 1;
    if (a == 'e' && b == 'n') return 0;
    return -1;
}

/* The language of the last valid "ui_language=<code>" line of a
 * desktop.cfg text (n bytes, not necessarily terminated), or -1. Leading
 * blanks are skipped; '#' and ';' lines are comments. */
static inline int cim_cfg_language(const char *text, size_t n)
{
    static const char key[] = "ui_language=";
    int found = -1;
    size_t i = 0;
    while (i < n) {
        size_t start = i;
        while (i < n && text[i] != '\n') i++;
        size_t end = i; if (i < n) i++;
        while (start < end && (text[start] == ' ' || text[start] == '\t')) start++;
        while (end > start && (text[end - 1] == '\r' || text[end - 1] == ' ' || text[end - 1] == '\t')) end--;
        size_t k = 0;
        while (k < sizeof(key) - 1 && start + k < end && text[start + k] == key[k]) k++;
        if (k != sizeof(key) - 1) continue;
        char value[16]; size_t v = 0;
        for (size_t p = start + k; p < end && v + 1 < sizeof(value); p++) value[v++] = text[p];
        value[v] = 0;
        if (start + k + v != end) continue;     /* overlong value */
        int id = cim_language(value);
        if (id >= 0) found = id;
    }
    return found;
}

/* Replace (or append) the ui_language line in a "key=value" line list
 * (desktop.cfg's extra text), keeping every other line in order. code NULL
 * removes the line. 0, or -1 when the result does not fit size. */
static inline int cim_cfg_store(char *lines, size_t size, const char *code)
{
    static const char key[] = "ui_language=";
    size_t r = 0, w = 0, n = 0;
    while (lines[n]) n++;
    while (r < n) {
        size_t start = r;
        while (r < n && lines[r] != '\n') r++;
        size_t len = r - start; if (r < n) r++;
        size_t k = 0;
        while (k < sizeof(key) - 1 && k < len && lines[start + k] == key[k]) k++;
        if (!len || k == sizeof(key) - 1) continue;
        for (size_t j = 0; j < len; j++) lines[w++] = lines[start + j];   /* w <= start: in place */
        lines[w++] = '\n';
    }
    lines[w] = 0;
    if (!code) return 0;
    size_t c = 0; while (code[c]) c++;
    if (w + sizeof(key) - 1 + c + 2 > size) return -1;
    for (size_t j = 0; j < sizeof(key) - 1; j++) lines[w++] = key[j];
    for (size_t j = 0; j < c; j++) lines[w++] = code[j];
    lines[w++] = '\n'; lines[w] = 0;
    return 0;
}

/* Validates a catalog image: magic, revision 0, every string in bounds and
 * NUL-terminated, originals strictly sorted. Returns the entry count, or
 * -1 when the image must not be used. */
static inline long cim_check(const uint8_t *d, size_t n)
{
    if (!d || n < 28 || n > CIM_MAX_BYTES || cim_u32(d) != CIM_MAGIC || cim_u32(d + 4)) return -1;
    uint32_t count = cim_u32(d + 8), originals = cim_u32(d + 12), translations = cim_u32(d + 16);
    if (count > CIM_MAX_ENTRIES || originals > n || translations > n ||
        (size_t)count * 8u > n - originals || (size_t)count * 8u > n - translations) return -1;
    const char *previous = NULL; uint32_t previous_len = 0;
    for (uint32_t i = 0; i < count; i++) {
        for (unsigned t = 0; t < 2; t++) {
            const uint8_t *e = d + (t ? translations : originals) + i * 8u;
            uint32_t len = cim_u32(e), at = cim_u32(e + 4);
            if (at > n || len >= n - at || d[at + len]) return -1;
        }
        const uint8_t *e = d + originals + i * 8u;
        const char *s = (const char *)d + cim_u32(e + 4); uint32_t len = cim_u32(e);
        if (previous) {   /* bytewise order of the first NUL-terminated part (strcmp) */
            uint32_t k = 0;
            while (k < len && k < previous_len && s[k] && s[k] == previous[k]) k++;
            unsigned char a = k < previous_len ? (unsigned char)previous[k] : 0;
            unsigned char b = k < len ? (unsigned char)s[k] : 0;
            if (a >= b) return -1;
        }
        previous = s; previous_len = len;
    }
    return (long)count;
}

/* Compare the original at s with context + '\004' + msgid (context may be
 * NULL), bytewise up to the original's first NUL, as strcmp would. */
static inline int cim_compare(const char *s, const char *context, const char *msgid)
{
    const unsigned char *a = (const unsigned char *)s;
    if (context) {
        const unsigned char *c = (const unsigned char *)context;
        while (*c && *a == *c) { a++; c++; }
        if (*c) return (int)*a - (int)*c;
        if (*a != (unsigned char)CIM_CONTEXT) return (int)*a - CIM_CONTEXT;
        a++;
    }
    const unsigned char *m = (const unsigned char *)msgid;
    while (*m && *a == *m) { a++; m++; }
    return (int)*a - (int)*m;
}

/* Binary search of a checked image; the translation (all plural forms,
 * NUL-separated) and its byte length, or NULL. An empty translation is
 * treated as missing. */
static inline const char *cim_find(const uint8_t *d, uint32_t count, const char *context, const char *msgid, uint32_t *length)
{
    uint32_t lo = 0, hi = count, originals = cim_u32(d + 12), translations = cim_u32(d + 16);
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        const char *s = (const char *)d + cim_u32(d + originals + mid * 8u + 4);
        int c = cim_compare(s, context, msgid);
        if (!c) {
            uint32_t len = cim_u32(d + translations + mid * 8u);
            if (!len) return NULL;
            if (length) *length = len;
            return (const char *)d + cim_u32(d + translations + mid * 8u + 4);
        }
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return NULL;
}

/* Plural form index: English and Italian share nplurals=2; plural=(n != 1). */
static inline unsigned cim_plural(unsigned long n) { return n != 1; }

/* The index-th NUL-separated form of a length-byte translation, or NULL. */
static inline const char *cim_form(const char *s, uint32_t length, unsigned index)
{
    uint32_t at = 0;
    for (unsigned i = 0; i < index; i++) {
        while (at < length && s[at]) at++;
        if (at >= length) return NULL;
        at++;
    }
    return at <= length && s[at] ? s + at : NULL;
}

/* "&File" -> "File", mark 1; "&&" -> "&". Returns the stripped length. */
static inline size_t cim_accel(const char *label, char *out, size_t size, unsigned *mark)
{
    size_t w = 0; unsigned m = 0;
    for (const char *p = label ? label : ""; *p; p++) {
        if (*p == '&') {
            if (p[1] == '&') p++;
            else if (p[1]) { if (!m) m = (unsigned)w + 1; continue; }
            else continue;
        }
        if (size && w + 1 < size) out[w] = *p;
        w++;
    }
    if (size) out[w < size ? w : size - 1] = 0;
    if (mark) *mark = m && m <= (w < size ? w : (size ? size - 1 : 0)) ? m : 0;
    return w;
}
#endif
