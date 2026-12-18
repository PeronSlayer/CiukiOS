/* SPDX-License-Identifier: MIT
 * fx-f9update round 5 (review r4 finding 1): one rule for every check that
 * compares a file name's extension with a fixed ASCII extension to decide
 * whether the file is a program, a script or a shortcut, so the check and
 * the HKCR lookup that later resolves the same name can never disagree.
 *
 * The registry compares key names with Unicode 16 default full case folding
 * and no normalization (apps/w32srv/registry.c wr_equal and
 * sdk/libreg/registry.c reg_name_equal, table sdk/libreg/casefold.h, from
 * https://www.unicode.org/Public/16.0.0/ucd/CaseFolding.txt status C and F).
 * HKCR is HKLM\Software\Classes, so HKCR\.j<U+017F> opens HKCR\.js. An
 * ASCII-only strcasecmp misses that.
 *
 * When one side is ASCII, the registry comparison reduces to this: an ASCII
 * letter folds to lower case, and a non-ASCII scalar can match only if its
 * full folding is made of ASCII alone. In CaseFolding.txt 16.0.0 that holds
 * for exactly eleven scalars, all in the BMP:
 *   U+00DF ss, U+017F s, U+1E9E ss, U+212A k, U+FB00 ff, U+FB01 fi,
 *   U+FB02 fl, U+FB03 ffi, U+FB04 ffl, U+FB05 st, U+FB06 st.
 * Every other non-ASCII scalar folds to text that contains a non-ASCII scalar
 * (or is not a scalar: ill-formed UTF-8, which wr_equal never matches), so
 * the names differ. tests/host/test_extension_fold.py derives the eleven from
 * casefold.h and checks these functions against the registry's own wr_equal,
 * so a regenerated table that adds a scalar fails the test until it is added
 * here.
 *
 * Consequence for callers: a comparison with an ASCII target that contains
 * none of "s", "k", "ff", "fi", "fl" (exe, com, bat, pif, cmd, url, elf, inf)
 * already agrees with the registry under strcasecmp; any other target uses
 * these functions. */
#ifndef CIUKI_LIBREG_EXTFOLD_H
#define CIUKI_LIBREG_EXTFOLD_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* The registry's full folding of the scalar UTF-8 encoded at s (avail bytes
 * readable) when it is one of the eleven non-ASCII scalars whose folding is
 * ASCII, with *bytes set to the length of its encoding; NULL for any other
 * byte sequence. */
static inline const char *ciuki_reg_ascii_folding(const unsigned char *s, size_t avail, size_t *bytes)
{
    static const struct { unsigned char utf8[3], n; uint16_t scalar; char fold[4]; } table[] = {
        {{0xc3, 0x9f, 0}, 2, 0x00df, "ss"}, {{0xc5, 0xbf, 0}, 2, 0x017f, "s"}, {{0xe1, 0xba, 0x9e}, 3, 0x1e9e, "ss"},
        {{0xe2, 0x84, 0xaa}, 3, 0x212a, "k"}, {{0xef, 0xac, 0x80}, 3, 0xfb00, "ff"}, {{0xef, 0xac, 0x81}, 3, 0xfb01, "fi"},
        {{0xef, 0xac, 0x82}, 3, 0xfb02, "fl"}, {{0xef, 0xac, 0x83}, 3, 0xfb03, "ffi"}, {{0xef, 0xac, 0x84}, 3, 0xfb04, "ffl"},
        {{0xef, 0xac, 0x85}, 3, 0xfb05, "st"}, {{0xef, 0xac, 0x86}, 3, 0xfb06, "st"}};
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++)
        if (avail >= table[i].n && s[0] == table[i].utf8[0] && s[1] == table[i].utf8[1] && (table[i].n == 2 || s[2] == table[i].utf8[2])) {
            *bytes = table[i].n; return table[i].fold;
        }
    return NULL;
}
/* The same for one UTF-16 code unit (all eleven are in the BMP). */
static inline const char *ciuki_reg_ascii_folding_u16(uint16_t c)
{
    switch (c) {
    case 0x00df: case 0x1e9e: return "ss";
    case 0x017f: return "s";
    case 0x212a: return "k";
    case 0xfb00: return "ff";
    case 0xfb01: return "fi";
    case 0xfb02: return "fl";
    case 0xfb03: return "ffi";
    case 0xfb04: return "ffl";
    case 0xfb05: case 0xfb06: return "st";
    default: return NULL;
    }
}
static inline unsigned char ciuki_reg_ascii_lower(unsigned char c) { return c >= 'A' && c <= 'Z' ? (unsigned char)(c + 32) : c; }
/* 1 when the UTF-8 text name[0..bytes) and the ASCII text ascii are the same
 * registry key name (wr_equal); ascii must be ASCII. */
static inline int ciuki_reg_name_is_n(const char *name, size_t bytes, const char *ascii)
{
    const unsigned char *s = (const unsigned char *)name, *end = s + bytes, *t = (const unsigned char *)ascii;
    while (s < end && *s) {
        if (*s < 0x80) { if (!*t || ciuki_reg_ascii_lower(*s) != ciuki_reg_ascii_lower(*t)) return 0; s++; t++; continue; }
        size_t n = 0; const char *fold = ciuki_reg_ascii_folding(s, (size_t)(end - s), &n);
        if (!fold) return 0;
        for (; *fold; fold++, t++) if (!*t || (unsigned char)*fold != ciuki_reg_ascii_lower(*t)) return 0;
        s += n;
    }
    return !*t;
}
static inline int ciuki_reg_name_is(const char *name, const char *ascii)
{
    return name && ascii && ciuki_reg_name_is_n(name, strlen(name), ascii);
}
/* The same for a NUL-terminated UTF-16 name (Win32 WCHAR text). */
static inline int ciuki_reg_name_is_u16(const uint16_t *name, const char *ascii)
{
    const unsigned char *t = (const unsigned char *)ascii;
    if (!name || !ascii) return 0;
    for (; *name; name++) {
        if (*name < 0x80) { if (!*t || ciuki_reg_ascii_lower((unsigned char)*name) != ciuki_reg_ascii_lower(*t)) return 0; t++; continue; }
        const char *fold = ciuki_reg_ascii_folding_u16(*name);
        if (!fold) return 0;
        for (; *fold; fold++, t++) if (!*t || (unsigned char)*fold != ciuki_reg_ascii_lower(*t)) return 0;
    }
    return !*t;
}
/* The extension of a file name or path: the text after the last '.' of its
 * last component ('/' or '\\' separated), NULL when there is none. */
static inline const char *ciuki_reg_extension(const char *name)
{
    const char *dot = NULL;
    for (const char *p = name; p && *p; p++) { if (*p == '/' || *p == '\\') dot = NULL; else if (*p == '.') dot = p; }
    return dot ? dot + 1 : NULL;
}
/* The dot that starts dotted_ext (ASCII, such as the shortcut extension) at
 * the end of name under the registry's folding, or NULL: the replacement for
 * strcasecmp(name + n - 4, dotted_ext). dotted_ext holds one dot, at its
 * start. */
static inline const char *ciuki_reg_suffix(const char *name, const char *dotted_ext)
{
    const char *ext = ciuki_reg_extension(name);
    return ext && dotted_ext && dotted_ext[0] == '.' && ciuki_reg_name_is(ext, dotted_ext + 1) ? ext - 1 : NULL;
}
/* 1 when the extension text ext (without its dot) is one of the ASCII
 * extensions of the NULL-terminated list, by the registry's folding. */
static inline int ciuki_reg_extension_in(const char *ext, const char *const *list)
{
    for (; ext && list && *list; list++) if (ciuki_reg_name_is(ext, *list)) return 1;
    return 0;
}
#endif
