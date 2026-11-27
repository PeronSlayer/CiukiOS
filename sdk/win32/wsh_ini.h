/* fx-bc-net7 (AX-14): the two small INI-style files of Windows Script Host,
 * shared by wscript/cscript, wshom.ocx and the native Files Properties.
 *
 *  - Internet shortcuts (.url): section [InternetShortcut], key URL=. The
 *    WshUrlShortcut object reads and writes only that key and keeps every
 *    other line (Internet Explorer adds [DEFAULT] BASEURL=, IconFile= and
 *    others), with WritePrivateProfileString's placement: a new key ends its
 *    section, a new section ends the file.
 *  - Script settings files (.wsh): [ScriptFile] Path= and [Options]
 *    Timeout=, DisplayLogo=, BatchMode=, written by the Script page of a
 *    script's Properties next to the script with the same name. Sources:
 *    Microsoft "Setting and Customizing Script Properties (.wsh)"
 *    https://learn.microsoft.com/en-us/previous-versions/windows/internet-explorer/ie-developer/windows-scripting/h8fe3wt9(v=vs.84)
 *    and the IIS 4.0 WSH overview (1998).
 *
 * Freestanding: no CRT, bytes in and out, ANSI (CP1252/UTF-8) text with CRLF
 * or LF line ends; keys and sections are case-insensitive, values trimmed.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_WSH_INI_H
#define CIUKI_WSH_INI_H
#include <stddef.h>

#define CIUKI_WSH_TIMEOUT_MAX 32767L   /* //T:nn limit of the hosts */
#define CIUKI_WSH_PATH 260
/* Each user includes only some helpers. */
#define CIUKI_INI static __attribute__((unused))

CIUKI_INI int ciuki_ini_lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
CIUKI_INI int ciuki_ini_space(int c) { return c == ' ' || c == '\t'; }
/* [a,a+n) equals the NUL-terminated b, ignoring ASCII case. */
CIUKI_INI int ciuki_ini_same(const char *a, size_t n, const char *b)
{
    size_t i = 0;
    for (; i < n && b[i]; i++) if (ciuki_ini_lower((unsigned char)a[i]) != ciuki_ini_lower((unsigned char)b[i])) return 0;
    return i == n && !b[i];
}
/* One line: start..end excludes the CR/LF; next is the following line. */
struct ciuki_ini_line { size_t start, end, next; };
CIUKI_INI int ciuki_ini_next(const char *text, size_t n, size_t at, struct ciuki_ini_line *l)
{
    if (at >= n) return 0;
    size_t e = at;
    while (e < n && text[e] != '\n' && text[e] != '\r') e++;
    l->start = at; l->end = e;
    if (e < n && text[e] == '\r') e++;
    if (e < n && text[e] == '\n') e++;
    l->next = e;
    return 1;
}
CIUKI_INI void ciuki_ini_trim(const char *text, size_t *a, size_t *b)
{
    while (*a < *b && ciuki_ini_space((unsigned char)text[*a])) (*a)++;
    while (*b > *a && ciuki_ini_space((unsigned char)text[*b - 1])) (*b)--;
}
/* A section header "[name]": 1 and its name range, else 0. */
CIUKI_INI int ciuki_ini_section(const char *text, const struct ciuki_ini_line *l, size_t *a, size_t *b)
{
    size_t s = l->start, e = l->end; ciuki_ini_trim(text, &s, &e);
    if (e - s < 2 || text[s] != '[' || text[e - 1] != ']') return 0;
    *a = s + 1; *b = e - 1; ciuki_ini_trim(text, a, b); return 1;
}
/* "key=value": 1 with both ranges trimmed, else 0 (comments start with ;). */
CIUKI_INI int ciuki_ini_pair(const char *text, const struct ciuki_ini_line *l, size_t *ka, size_t *kb, size_t *va, size_t *vb)
{
    size_t s = l->start, e = l->end; ciuki_ini_trim(text, &s, &e);
    if (s == e || text[s] == ';') return 0;
    size_t eq = s; while (eq < e && text[eq] != '=') eq++;
    if (eq == e) return 0;
    *ka = s; *kb = eq; ciuki_ini_trim(text, ka, kb);
    *va = eq + 1; *vb = e; ciuki_ini_trim(text, va, vb);
    return *ka < *kb;
}
/* Value of [section] key. 1 found (copied, NUL-terminated), 0 absent, -1 too
 * long for out. The first occurrence wins, as GetPrivateProfileString. */
CIUKI_INI int ciuki_ini_get(const char *text, size_t n, const char *section, const char *key, char *out, size_t cap)
{
    struct ciuki_ini_line l; size_t at = 0, a, b, ka, kb, va, vb; int inside = 0;
    if (!cap) return -1;
    out[0] = 0;
    while (ciuki_ini_next(text, n, at, &l)) {
        at = l.next;
        if (ciuki_ini_section(text, &l, &a, &b)) { inside = ciuki_ini_same(text + a, b - a, section); continue; }
        if (!inside || !ciuki_ini_pair(text, &l, &ka, &kb, &va, &vb) || !ciuki_ini_same(text + ka, kb - ka, key)) continue;
        if (vb - va >= cap) return -1;
        for (size_t i = va; i < vb; i++) out[i - va] = text[i];
        out[vb - va] = 0;
        return 1;
    }
    return 0;
}
CIUKI_INI size_t ciuki_ini_len(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
CIUKI_INI int ciuki_ini_put(char *out, size_t cap, size_t *at, const char *bytes, size_t n)
{
    if (n > cap || *at > cap - n) return 0;
    for (size_t i = 0; i < n; i++) out[*at + i] = bytes[i];
    *at += n; return 1;
}
/* Copy text to out with [section] key=value set (WritePrivateProfileString
 * placement). Returns the new length, or 0 when out is too small or the
 * section, key or value contains a line break or bracket/equals that would
 * change the file's structure. out must not overlap text. */
CIUKI_INI size_t ciuki_ini_set(const char *text, size_t n, const char *section, const char *key, const char *value,
                            char *out, size_t cap)
{
    for (const char *p = value; *p; p++) if (*p == '\r' || *p == '\n') return 0;
    for (const char *p = key; *p; p++) if (*p == '\r' || *p == '\n' || *p == '=' || *p == '[') return 0;
    for (const char *p = section; *p; p++) if (*p == '\r' || *p == '\n' || *p == ']') return 0;
    if (!*key || !*section) return 0;
    struct ciuki_ini_line l; size_t at = 0, o = 0, a, b, ka, kb, va, vb, insert = (size_t)-1, replace_a = 0, replace_b = 0;
    int inside = 0, found = 0, seen = 0;
    while (ciuki_ini_next(text, n, at, &l)) {
        at = l.next;
        if (ciuki_ini_section(text, &l, &a, &b)) {
            inside = !seen && ciuki_ini_same(text + a, b - a, section);
            if (inside) { seen = 1; insert = l.next; }
            continue;
        }
        if (inside && !found && ciuki_ini_pair(text, &l, &ka, &kb, &va, &vb) && ciuki_ini_same(text + ka, kb - ka, key)) {
            found = 1; replace_a = va; replace_b = vb;   /* the key keeps its spelling */
        }
        /* The key follows the section's last non-blank line; blank lines
         * stay in the gap before the next section. */
        if (inside && !found) { size_t s = l.start, e = l.end; ciuki_ini_trim(text, &s, &e); if (s != e) insert = l.next; }
    }
    const char *eol = "\r\n";
    size_t kn = ciuki_ini_len(key), vn = ciuki_ini_len(value), sn = ciuki_ini_len(section);
    if (found) {
        if (!ciuki_ini_put(out, cap, &o, text, replace_a) || !ciuki_ini_put(out, cap, &o, value, vn) ||
            !ciuki_ini_put(out, cap, &o, text + replace_b, n - replace_b)) return 0;
        return o;
    }
    if (seen) {
        /* The key closes the section; a section ending the file without a
         * final line break gets one first. */
        int need_break = insert == n && n && text[n - 1] != '\n';
        if (!ciuki_ini_put(out, cap, &o, text, insert) || (need_break && !ciuki_ini_put(out, cap, &o, eol, 2)) ||
            !ciuki_ini_put(out, cap, &o, key, kn) || !ciuki_ini_put(out, cap, &o, "=", 1) ||
            !ciuki_ini_put(out, cap, &o, value, vn) || !ciuki_ini_put(out, cap, &o, eol, 2) ||
            !ciuki_ini_put(out, cap, &o, text + insert, n - insert)) return 0;
        return o;
    }
    if (!ciuki_ini_put(out, cap, &o, text, n) || (n && text[n - 1] != '\n' && !ciuki_ini_put(out, cap, &o, eol, 2)) ||
        !ciuki_ini_put(out, cap, &o, "[", 1) || !ciuki_ini_put(out, cap, &o, section, sn) || !ciuki_ini_put(out, cap, &o, "]", 1) ||
        !ciuki_ini_put(out, cap, &o, eol, 2) || !ciuki_ini_put(out, cap, &o, key, kn) || !ciuki_ini_put(out, cap, &o, "=", 1) ||
        !ciuki_ini_put(out, cap, &o, value, vn) || !ciuki_ini_put(out, cap, &o, eol, 2)) return 0;
    return o;
}

/* ---- .wsh script settings ---- */
struct ciuki_wsh_settings {
    char path[CIUKI_WSH_PATH];      /* [ScriptFile] Path= */
    long timeout;                   /* seconds, 0 = no limit */
    int logo, batch;
    int has_timeout, has_logo, has_batch;
};
CIUKI_INI int ciuki_wsh_number(const char *s, long max, long *out)
{
    long v = 0;
    if (!*s) return 0;
    for (; *s; s++) { if (*s < '0' || *s > '9') return 0; v = v * 10 + (*s - '0'); if (v > max) return 0; }
    *out = v; return 1;
}
/* 0 with the settings, -1 when there is no usable [ScriptFile] Path. An
 * option with a malformed value is ignored (the user default applies). */
CIUKI_INI int ciuki_wsh_parse(const char *text, size_t n, struct ciuki_wsh_settings *s)
{
    char value[16]; long v;
    for (size_t i = 0; i < sizeof(*s); i++) ((char *)s)[i] = 0;
    if (ciuki_ini_get(text, n, "ScriptFile", "Path", s->path, sizeof(s->path)) != 1 || !s->path[0]) return -1;
    if (ciuki_ini_get(text, n, "Options", "Timeout", value, sizeof(value)) == 1 && ciuki_wsh_number(value, CIUKI_WSH_TIMEOUT_MAX, &v))
        s->timeout = v, s->has_timeout = 1;
    if (ciuki_ini_get(text, n, "Options", "DisplayLogo", value, sizeof(value)) == 1 && ciuki_wsh_number(value, 1, &v))
        s->logo = (int)v, s->has_logo = 1;
    if (ciuki_ini_get(text, n, "Options", "BatchMode", value, sizeof(value)) == 1 && ciuki_wsh_number(value, 1, &v))
        s->batch = (int)v, s->has_batch = 1;
    return 0;
}
CIUKI_INI void ciuki_wsh_decimal(long v, char out[8])
{
    char t[8]; int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 7);
    for (int i = 0; i < n; i++) out[i] = t[n - 1 - i];
    out[n] = 0;
}
/* Rewrite (or create, text may be empty) a .wsh keeping unrelated lines.
 * Returns the length or 0 (too small, invalid value). scratch must hold cap bytes. */
CIUKI_INI size_t ciuki_wsh_format(const char *text, size_t n, const struct ciuki_wsh_settings *s, char *out, char *scratch, size_t cap)
{
    char number[8];
    if (!s->path[0] || s->timeout < 0 || s->timeout > CIUKI_WSH_TIMEOUT_MAX) return 0;
    size_t len = ciuki_ini_set(text, n, "ScriptFile", "Path", s->path, out, cap);
    ciuki_wsh_decimal(s->timeout, number);
    if (len) len = ciuki_ini_set(out, len, "Options", "Timeout", number, scratch, cap);
    if (len) len = ciuki_ini_set(scratch, len, "Options", "DisplayLogo", s->logo ? "1" : "0", out, cap);
    if (len) len = ciuki_ini_set(out, len, "Options", "BatchMode", s->batch ? "1" : "0", scratch, cap);
    if (len) for (size_t i = 0; i < len; i++) out[i] = scratch[i];
    return len;
}
/* script.vbs -> script.wsh (the Properties page's file); 0 when the name
 * has no extension or does not fit. */
CIUKI_INI int ciuki_wsh_companion(const char *script, char *out, size_t cap)
{
    size_t n = ciuki_ini_len(script), dot = n;
    while (dot && script[dot - 1] != '.' && script[dot - 1] != '/' && script[dot - 1] != '\\') dot--;
    if (!dot || script[dot - 1] != '.' || dot + 4 > cap) return 0;
    for (size_t i = 0; i < dot; i++) out[i] = script[i];
    out[dot] = 'w'; out[dot + 1] = 's'; out[dot + 2] = 'h'; out[dot + 3] = 0;
    return 1;
}
#endif
